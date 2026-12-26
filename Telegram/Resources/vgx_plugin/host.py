# VgxGram plugin host (Python plugins).
# Runs as a sidecar process: python.exe -c <bootstrap> --events-dir ... --send-dir ...
# C++ writes event JSON files into --events-dir; this host processes them
# (channel log, triggers, farm, plugin handlers) and may write send-request
# files into --send-dir. UI state is published in --state-dir/status.json.
#
# Plugin contract:
#   PLUGIN = {
#       "name": "...", "version": "1.0", "author": "...",
#       "description": "...", "permissions": ["messages:read", "messages:send"],
#   }
#   vgx.on('message' | 'item', handler)
#   vgx.command(name, title)(handler)  /  vgx.command(name, title, handler)
#   vgx.triggers = {'trigger': 'reply'}
#   vgx.farm = {'chat_id': ..., 'reply': '...'}
#   vgx.send(chat_id, text), vgx.reply(event, text), vgx.log(text)
#   storage  (per-plugin persistent dict, auto-saved to storage/<plugin>.json)
#
# Permissions are granted by the C++ UI in <state-dir>/permissions.json:
#   { "greeting.py": ["messages:read", "messages:send"] }
# Without "messages:send" the plugin cannot send (PermissionError);
# without "messages:read" message handlers receive events without text
# and sender metadata.

import argparse
import ast
import json
import os
import time
import traceback


API_VERSION = 3

LEGACY_PERMISSIONS = ['messages:read', 'messages:send']

PERMISSION_ALIASES = {
	'messages': ['messages:read', 'messages:send'],
	'chats': ['chats:read'],
	'files': ['files:plugin'],
}

KNOWN_PERMISSIONS = (
	'messages:read',
	'messages:send',
	'chats:read',
	'network',
	'files:plugin',
	'clipboard',
	'ui',
)


def normalize_permissions(values):
	result = []
	if not isinstance(values, (list, tuple, set)):
		return result
	for raw in values:
		name = str(raw).strip().lower()
		if not name:
			continue
		expanded = PERMISSION_ALIASES.get(name, [name])
		for perm in expanded:
			if perm not in result:
				result.append(perm)
	return result


class Storage:
	"""Persistent dict for a single plugin. Changes are saved immediately."""

	def __init__(self, path):
		self._path = path
		self._data = {}
		try:
			with open(path, 'r', encoding='utf-8') as f:
				loaded = json.load(f)
			if isinstance(loaded, dict):
				self._data = loaded
		except Exception:
			pass

	def _save(self):
		try:
			os.makedirs(os.path.dirname(self._path), exist_ok=True)
			tmp = self._path + '.tmp'
			with open(tmp, 'w', encoding='utf-8') as f:
				json.dump(self._data, f, ensure_ascii=False, indent=2)
			os.replace(tmp, self._path)
		except Exception:
			pass

	def get(self, key, default=None):
		return self._data.get(key, default)

	def set(self, key, value):
		self._data[key] = value
		self._save()

	def update(self, values):
		self._data.update(values)
		self._save()

	def pop(self, key, default=None):
		result = self._data.pop(key, default)
		self._save()
		return result

	def clear(self):
		self._data.clear()
		self._save()

	def keys(self):
		return self._data.keys()

	def values(self):
		return self._data.values()

	def items(self):
		return self._data.items()

	def __contains__(self, key):
		return key in self._data

	def __getitem__(self, key):
		return self._data[key]

	def __setitem__(self, key, value):
		self._data[key] = value
		self._save()

	def __delitem__(self, key):
		del self._data[key]
		self._save()

	def __iter__(self):
		return iter(self._data)

	def __len__(self):
		return len(self._data)


class PluginAPI:
	"""Per-plugin API exposed to the plugin as the global `vgx`.

	Every plugin gets its own object, so permissions and registered handlers
	belong to exactly one plugin file.
	"""

	def __init__(self, host, plugin_name):
		self.host = host
		self.plugin_name = plugin_name
		self.message_handlers = []
		self.item_handlers = []
		self._commands = []
		self._triggers = {}
		self._farm = None

	def has_permission(self, permission):
		return self.host.has_permission(self.plugin_name, permission)

	def require(self, permission):
		if not self.has_permission(permission):
			self.host.write_log(
				'[permission] %s: denied %s' % (self.plugin_name, permission))
			raise PermissionError('нет разрешения %s' % permission)

	@property
	def permissions(self):
		return [
			perm for perm in self.host.declared_for(self.plugin_name)
			if self.has_permission(perm)
		]

	@property
	def triggers(self):
		return self._triggers

	@triggers.setter
	def triggers(self, value):
		if value is None:
			return
		self.require('messages:send')
		merged = dict(self._triggers)
		merged.update(dict(value))
		self._triggers = merged

	@property
	def farm(self):
		return self._farm

	@farm.setter
	def farm(self, value):
		if value is None:
			self._farm = None
			return
		self.require('messages:send')
		self._farm = dict(value)

	def on(self, event, handler=None):
		if callable(event):
			# decorator usage: @vgx.on
			handler = event
			event = 'message'
		if handler is None:
			# decorator usage: @vgx.on('message')
			def register(fn):
				self.on(event, fn)
				return fn
			return register
		if event == 'message':
			if handler not in self.message_handlers:
				self.message_handlers.append(handler)
		elif event == 'item':
			if handler not in self.item_handlers:
				self.item_handlers.append(handler)
		else:
			raise ValueError('unknown event: %s' % event)
		return handler

	def command(self, name, title=None, handler=None):
		"""Register a command shown as a button in the plugin settings.

		@vgx.command('hello', 'Поздороваться')
		def hello(event): ...

		or: vgx.command('hello', 'Поздороваться', hello)
		"""
		def register(fn):
			self._commands.append({
				'name': str(name),
				'title': str(title or name),
				'handler': fn,
			})
			return fn
		if handler is not None:
			return register(handler)
		return register

	def send(self, chat_id, text):
		self.require('messages:send')
		self.host.write_send_request(self.plugin_name, chat_id, text)

	def reply(self, event, text):
		self.require('messages:send')
		chat_id = event.get('chat_id') if isinstance(event, dict) else None
		if chat_id is not None:
			self.host.write_send_request(self.plugin_name, chat_id, text)

	def log(self, text):
		self.host.write_log('[plugin:%s] %s' % (self.plugin_name, text))

	def scrub_event(self, event):
		"""Hide text and sender data from plugins without messages:read."""
		if self.has_permission('messages:read'):
			return event
		allowed = ('type', 'chat_id', 'item_id', 'is_channel')
		result = {key: event[key] for key in allowed if key in event}
		result['text'] = ''
		return result


class Host:
	def __init__(
			self,
			events_dir,
			send_dir,
			plugins_dir,
			channel_log,
			log,
			state_dir):
		self.events_dir = events_dir
		self.send_dir = send_dir
		self.plugins_dir = plugins_dir
		self.channel_log = channel_log
		self.log = log
		self.state_dir = state_dir or os.path.dirname(plugins_dir)
		self.seen_events = set()
		self.counter = 0
		self.loaded = {}
		self.files = {}
		self.disabled = set()
		self.permissions = {}
		self.last_status = None

	def write_log(self, text):
		if self.log:
			try:
				with open(self.log, 'a', encoding='utf-8') as f:
					f.write('%s %s\n' % (time.strftime('%H:%M:%S'), text))
			except OSError:
				pass

	def write_send_request(self, plugin_name, chat_id, text):
		self.counter += 1
		path = os.path.join(
			self.send_dir,
			'req_%d_%d.json' % (os.getpid(), self.counter))
		with open(path, 'w', encoding='utf-8') as f:
			json.dump({
				'plugin': plugin_name,
				'chat_id': chat_id,
				'text': text,
			}, f, ensure_ascii=False)
			f.write('\n')
		self.write_log('[audit] %s: send chat=%s' % (plugin_name, chat_id))

	# -- permission lookups --------------------------------------------------

	def read_permissions(self):
		path = os.path.join(self.state_dir, 'permissions.json')
		try:
			with open(path, 'r', encoding='utf-8') as f:
				data = json.load(f)
			if isinstance(data, dict):
				self.permissions = {
					str(name): normalize_permissions(value)
					for name, value in data.items()
				}
		except Exception:
			# Keep the previous grants during an atomic-write gap.
			pass

	def has_permission(self, plugin_name, permission):
		return permission in self.permissions.get(plugin_name, ())

	def granted_for(self, plugin_name):
		return sorted(set(self.permissions.get(plugin_name, ())))

	def declared_for(self, plugin_name):
		record = self.files.get(plugin_name)
		if record is not None:
			meta = record.get('meta', {})
			return meta.get('permissions', [])
		return []

	# -- event processing ---------------------------------------------------

	def scan_events(self):
		try:
			names = os.listdir(self.events_dir)
		except OSError:
			return
		for name in sorted(names):
			if not name.endswith('.json') or name in self.seen_events:
				continue
			self.seen_events.add(name)
			path = os.path.join(self.events_dir, name)
			try:
				with open(path, 'r', encoding='utf-8') as f:
					event = json.load(f)
			except Exception as exc:
				self.write_log('[host error] %s: %s' % (name, exc))
				self._remove_event(path)
				continue
			self.handle_event(event)
			self._remove_event(path)

	def _remove_event(self, path):
		try:
			os.remove(path)
		except OSError:
			pass

	def handle_event(self, event):
		etype = event.get('type')
		if etype == 'action':
			self.handle_action(event)
			return
		if etype == 'message':
			if event.get('is_channel') and self.channel_log:
				try:
					with open(self.channel_log, 'a', encoding='utf-8') as f:
						f.write('%s\n' % event.get('text', ''))
				except OSError:
					pass
			text = event.get('text', '')
			trigger_matched = False
			for name in sorted(self.loaded.keys()):
				record = self.loaded[name]
				api = record.get('api') if record.get('loaded') else None
				if api is None or not api.triggers:
					continue
				if not api.has_permission('messages:send'):
					continue
				for trigger, reply in api.triggers.items():
					if trigger in text:
						try:
							api.send(event.get('chat_id'), reply)
						except Exception as exc:
							self.write_log('[plugin trigger error] %s: %s' % (
								name, exc))
						trigger_matched = True
						break
				if trigger_matched:
					break
			farm_api = None
			for name in sorted(self.loaded.keys()):
				record = self.loaded[name]
				api = record.get('api') if record.get('loaded') else None
				if api is not None and api.farm is not None:
					farm_api = api
			if farm_api is not None:
				try:
					farm_api.send(
						farm_api.farm['chat_id'],
						farm_api.farm['reply'])
				except Exception as exc:
					self.write_log('[plugin farm error] %s: %s' % (
						farm_api.plugin_name, exc))
			for name in sorted(self.loaded.keys()):
				record = self.loaded[name]
				api = record.get('api') if record.get('loaded') else None
				if api is None:
					continue
				payload = api.scrub_event(event)
				for handler in list(api.message_handlers):
					try:
						handler(payload)
					except Exception as exc:
						self.write_log('[plugin handler error] %s: %s' % (
							name, exc))
		elif etype == 'item':
			for name in sorted(self.loaded.keys()):
				record = self.loaded[name]
				api = record.get('api') if record.get('loaded') else None
				if api is None:
					continue
				payload = api.scrub_event(event)
				for handler in list(api.item_handlers):
					try:
						handler(payload)
					except Exception as exc:
						self.write_log('[plugin handler error] %s: %s' % (
							name, exc))

	def handle_action(self, event):
		plugin = event.get('plugin')
		name = event.get('name')
		record = self.loaded.get(plugin)
		api = record.get('api') if record and record.get('loaded') else None
		if not api:
			self.write_log('[action] plugin not loaded: %s' % plugin)
			return
		for command in api._commands:
			if command['name'] == name:
				try:
					command['handler'](event)
				except Exception as exc:
					self.write_log('[plugin command error] %s/%s: %s' % (
						plugin, name, exc))
				return
		self.write_log('[action] unknown command: %s/%s' % (plugin, name))

	# -- plugin loading with hot reload ------------------------------------

	def read_disabled(self):
		path = os.path.join(self.state_dir, 'disabled.json')
		try:
			with open(path, 'r', encoding='utf-8') as f:
				data = json.load(f)
			if isinstance(data, list):
				self.disabled = set(str(x) for x in data)
				return
		except Exception:
			pass
		self.disabled = set()

	def scan_plugins(self):
		"""Scan the plugins dir: load new .py, reload changed, unload removed."""
		self.read_disabled()
		self.read_permissions()
		try:
			names = sorted(os.listdir(self.plugins_dir))
		except OSError:
			names = []
		current = set()
		for name in names:
			if name.endswith('.py') and not name.startswith('_'):
				current.add(name)
				if name in self.disabled:
					if name in self.loaded:
						self.unload_plugin(name)
					self.files[name] = self.read_meta_only(name)
				else:
					self.load_or_reload(name)
		for name in list(self.loaded.keys()):
			if name not in current:
				self.unload_plugin(name)
		for name in list(self.files.keys()):
			if name not in current:
				self.files.pop(name, None)
		self.write_status()

	def load_plugins(self):
		self.scan_plugins()

	def read_source(self, name):
		path = os.path.join(self.plugins_dir, name)
		try:
			with open(path, 'r', encoding='utf-8') as f:
				return f.read()
		except OSError:
			return None

	def read_meta_only(self, name):
		"""Read manifest of a disabled plugin without executing it."""
		source = self.read_source(name)
		meta = self.default_meta(name)
		if source:
			meta.update(self.extract_meta(source, name))
		return {
			'source': source,
			'meta': meta,
			'loaded': False,
			'error': '',
			'commands': [],
			'api': None,
			'granted': self.granted_for(name),
		}

	def default_meta(self, name):
		stem = name[:-3] if name.endswith('.py') else name
		return {
			'name': stem,
			'version': '',
			'author': '',
			'description': '',
			'permissions': list(LEGACY_PERMISSIONS),
		}

	def extract_meta(self, source, name):
		"""Read PLUGIN = {...} from the source without executing it."""
		meta = {}
		try:
			tree = ast.parse(source)
			for node in tree.body:
				if not isinstance(node, ast.Assign):
					continue
				for target in node.targets:
					if not isinstance(target, ast.Name) or target.id != 'PLUGIN':
						continue
					raw = ast.literal_eval(node.value)
					if not isinstance(raw, dict):
						continue
					for key in ('name', 'version', 'author', 'description'):
						if raw.get(key):
							meta[key] = str(raw.get(key))
					if 'permissions' in raw:
						meta['permissions'] = normalize_permissions(
							raw.get('permissions'))
					else:
						# Legacy plugin without explicit permissions.
						meta['permissions'] = list(LEGACY_PERMISSIONS)
		except Exception:
			pass
		return meta

	def unload_plugin(self, name):
		self.loaded.pop(name, None)

	def load_or_reload(self, name):
		path = os.path.join(self.plugins_dir, name)
		source = self.read_source(name)
		if source is None:
			return
		granted = self.granted_for(name)
		record = self.loaded.get(name)
		if (
			record is not None
			and record.get('source') == source
			and record.get('granted') == granted
		):
			return
		if record is not None:
			self.unload_plugin(name)
		meta = self.default_meta(name)
		meta.update(self.extract_meta(source, name))
		api = PluginAPI(self, name)
		storage_path = os.path.join(
			self.state_dir, 'storage', name[:-3] + '.json')
		namespace = {
			'vgx': api,
			'storage': Storage(storage_path),
			'__name__': name[:-3],
			'__file__': path,
		}
		error = ''
		try:
			exec(compile(source, path, 'exec'), namespace)
		except Exception as exc:
			error = '%s: %s' % (type(exc).__name__, exc)
			self.write_log('[plugin load error] %s: %s' % (path, error))
		record = {
			'source': source,
			'meta': meta,
			'commands': list(api._commands) if not error else [],
			'loaded': not error,
			'error': error,
			'api': api if not error else None,
			'granted': granted,
		}
		self.loaded[name] = record
		self.files[name] = record

	# -- status publishing --------------------------------------------------

	def build_status(self):
		plugins = []
		for name in sorted(self.files.keys()):
			record = self.files[name]
			meta = record.get('meta', {})
			loaded = bool(record.get('loaded'))
			commands = []
			if loaded:
				api = record.get('api')
				if api is not None:
					for command in api._commands:
						commands.append({
							'name': command['name'],
							'title': command['title'],
						})
			declared = meta.get('permissions', [])
			granted = [
				perm for perm in declared
				if self.has_permission(name, perm)
			]
			plugins.append({
				'file': name,
				'name': meta.get('name') or name[:-3],
				'version': meta.get('version', ''),
				'author': meta.get('author', ''),
				'description': meta.get('description', ''),
				'permissions': declared,
				'granted': granted,
				'enabled': name not in self.disabled,
				'loaded': loaded,
				'error': record.get('error', ''),
				'commands': commands,
			})
		return {
			'api': API_VERSION,
			'updated': int(time.time()),
			'plugins': plugins,
		}

	def write_status(self):
		status = self.build_status()
		signature = json.dumps(status, ensure_ascii=False, sort_keys=True)
		if signature == self.last_status:
			return
		self.last_status = signature
		try:
			os.makedirs(self.state_dir, exist_ok=True)
			path = os.path.join(self.state_dir, 'status.json')
			tmp = path + '.tmp'
			with open(tmp, 'w', encoding='utf-8') as f:
				json.dump(status, f, ensure_ascii=False, indent=2)
			os.replace(tmp, path)
		except Exception as exc:
			self.write_log('[host error] status: %s' % exc)


def main():
	parser = argparse.ArgumentParser()
	parser.add_argument('--events-dir', required=True)
	parser.add_argument('--send-dir', required=True)
	parser.add_argument('--plugins', required=True)
	parser.add_argument('--channel-log')
	parser.add_argument('--log')
	parser.add_argument('--state-dir')
	args = parser.parse_args()

	host = Host(
		args.events_dir,
		args.send_dir,
		args.plugins,
		args.channel_log,
		args.log,
		args.state_dir)
	host.write_log('[host] started, api=%d, plugins=%s' % (
		API_VERSION, args.plugins))
	while True:
		try:
			host.scan_plugins()
			host.scan_events()
		except Exception:
			host.write_log('[host loop error] %s' % traceback.format_exc())
		time.sleep(0.2)
