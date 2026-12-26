# VgxGram plugin host (Python plugins).
# Runs as a sidecar process: python.exe -c <bootstrap> --events-dir ... --send-dir ...
# C++ writes event JSON files into --events-dir; this host processes them
# (channel log, triggers, farm, plugin handlers) and may write send-request
# files into --send-dir. UI state is published in --state-dir/status.json.
#
# Plugin contract:
#   PLUGIN = {
#       "name": "...", "version": "1.0", "author": "...",
#       "description": "...", "permissions": ["messages", "network"],
#   }
#   vgx.on('message' | 'item', handler)
#   vgx.command(name, title)(handler)  /  vgx.command(name, title, handler)
#   vgx.triggers = {'trigger': 'reply'}
#   vgx.farm = {'chat_id': ..., 'reply': '...'}
#   vgx.send(chat_id, text), vgx.reply(event, text), vgx.log(text)
#   storage  (per-plugin persistent dict, auto-saved to storage/<plugin>.json)

import argparse
import ast
import json
import os
import time
import traceback


API_VERSION = 2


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
	"""Shared API exposed to plugins as the global `vgx`."""

	def __init__(self, host):
		self.host = host
		self.message_handlers = []
		self.item_handlers = []
		self._commands = []
		self._triggers = {}
		self._farm = None

	@property
	def triggers(self):
		return self._triggers

	@triggers.setter
	def triggers(self, value):
		if value is None:
			return
		merged = dict(self._triggers)
		merged.update(dict(value))
		self._triggers = merged

	@property
	def farm(self):
		return self._farm

	@farm.setter
	def farm(self, value):
		self._farm = None if value is None else dict(value)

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
		self.host.write_send_request(chat_id, text)

	def reply(self, event, text):
		chat_id = event.get('chat_id') if isinstance(event, dict) else None
		if chat_id is not None:
			self.host.write_send_request(chat_id, text)

	def log(self, text):
		self.host.write_log('[plugin] %s' % text)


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
		self.api = PluginAPI(self)
		self.seen_events = set()
		self.counter = 0
		self.loaded = {}
		self.files = {}
		self.disabled = set()
		self.last_status = None

	def write_log(self, text):
		if self.log:
			try:
				with open(self.log, 'a', encoding='utf-8') as f:
					f.write('%s %s\n' % (time.strftime('%H:%M:%S'), text))
			except OSError:
				pass

	def write_send_request(self, chat_id, text):
		self.counter += 1
		path = os.path.join(
			self.send_dir,
			'req_%d_%d.json' % (os.getpid(), self.counter))
		with open(path, 'w', encoding='utf-8') as f:
			json.dump({'chat_id': chat_id, 'text': text}, f, ensure_ascii=False)
			f.write('\n')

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
			for trigger, reply in self.api.triggers.items():
				if trigger in text:
					self.api.send(event.get('chat_id'), reply)
					break
			if self.api.farm is not None:
				self.api.send(
					self.api.farm['chat_id'],
					self.api.farm['reply'])
			for handler in list(self.api.message_handlers):
				try:
					handler(event)
				except Exception as exc:
					self.write_log('[plugin handler error] %s' % exc)
		elif etype == 'item':
			for handler in list(self.api.item_handlers):
				try:
					handler(event)
				except Exception as exc:
					self.write_log('[plugin handler error] %s' % exc)

	def handle_action(self, event):
		plugin = event.get('plugin')
		name = event.get('name')
		record = self.loaded.get(plugin)
		if not record or not record.get('loaded'):
			self.write_log('[action] plugin not loaded: %s' % plugin)
			return
		for command in record.get('commands', ()):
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
		}

	def default_meta(self, name):
		stem = name[:-3] if name.endswith('.py') else name
		return {
			'name': stem,
			'version': '',
			'author': '',
			'description': '',
			'permissions': [],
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
					perms = raw.get('permissions')
					if isinstance(perms, (list, tuple)):
						meta['permissions'] = [str(x) for x in perms]
		except Exception:
			pass
		return meta

	def unload_plugin(self, name):
		record = self.loaded.pop(name, None)
		if not record:
			return
		for handler in record['handlers']:
			try:
				if handler in self.api.message_handlers:
					self.api.message_handlers.remove(handler)
			except ValueError:
				pass
			try:
				if handler in self.api.item_handlers:
					self.api.item_handlers.remove(handler)
			except ValueError:
				pass
		# drop this plugin's trigger keys if no other plugin declares them
		for key in record.get('trig_keys', ()):
			if not any(key in r.get('trig_keys', ()) for r in self.loaded.values()):
				self.api.triggers.pop(key, None)
		farm = record.get('farm')
		if farm is not None and self.api.farm == farm:
			self.api.farm = None

	def load_or_reload(self, name):
		path = os.path.join(self.plugins_dir, name)
		source = self.read_source(name)
		if source is None:
			return
		record = self.loaded.get(name)
		if record is not None and record['source'] == source:
			return
		if record is not None:
			self.unload_plugin(name)
		before_msg = set(self.api.message_handlers)
		before_item = set(self.api.item_handlers)
		before_cmds = list(self.api._commands)
		prev_trig_keys = set(self.api.triggers.keys())
		prev_farm = self.api.farm
		meta = self.default_meta(name)
		meta.update(self.extract_meta(source, name))
		storage_path = os.path.join(
			self.state_dir, 'storage', name[:-3] + '.json')
		namespace = {
			'vgx': self.api,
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
		after_msg = set(self.api.message_handlers)
		after_item = set(self.api.item_handlers)
		new_handlers = [h for h in after_msg if h not in before_msg]
		new_handlers += [h for h in after_item if h not in before_item]
		new_cmds = [c for c in self.api._commands if c not in before_cmds]
		new_trig_keys = [k for k in self.api.triggers if k not in prev_trig_keys]
		farm = self.api.farm if self.api.farm != prev_farm else None
		record = {
			'source': source,
			'meta': meta,
			'handlers': new_handlers,
			'commands': new_cmds,
			'trig_keys': new_trig_keys,
			'farm': farm,
			'loaded': not error,
			'error': error,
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
				for command in record.get('commands', ()):
					commands.append({
						'name': command['name'],
						'title': command['title'],
					})
			plugins.append({
				'file': name,
				'name': meta.get('name') or name[:-3],
				'version': meta.get('version', ''),
				'author': meta.get('author', ''),
				'description': meta.get('description', ''),
				'permissions': meta.get('permissions', []),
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
