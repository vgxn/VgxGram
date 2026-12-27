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
#       "requires": [], "api_version": 5, "update_url": "",
#       "settings": [{"key": "mode", "type": "select", "title": "...", ...}],
#   }
#   vgx.on('message' | 'item' | 'settings' | 'edit' | 'delete' | 'reaction'
#          | 'chat_open' | 'chat_close' | 'notification' | 'typed_command'
#          | 'startup' | 'shutdown' | 'my:event', handler)
#   vgx.emit('my:event', data)          # plugin-to-plugin event bus
#   vgx.menu(title, handler)           # message context menu item (needs ui)
#   vgx.dialog(title, fields, handler) # input dialog (needs ui)
#   vgx.toast(text)                    # toast notification (needs ui)
#   vgx.setting(key, default=None)     # current plugin setting value
#   vgx.command(name, title)(handler)  /  vgx.command(name, title, handler)
#   vgx.triggers = {'trigger': 'reply'}
#   vgx.farm = {'chat_id': ..., 'reply': '...'}
#   vgx.send(chat_id, text, reply_to=None)
#   vgx.send_file(chat_id, path, caption='', reply_to=None)
#   vgx.edit(chat_id, message_id, text), vgx.delete(chat_id, message_id)
#   vgx.forward(chat_id, message_id, to_chat_id)
#   vgx.react(chat_id, message_id, emoji), vgx.mark_read(chat_id, message_id)
#   vgx.reply(event, text), vgx.log(text)
#   vgx.every(seconds, handler), vgx.after(seconds, handler),
#   vgx.daily('HH:MM', handler), vgx.schedule(when, handler)
#   vgx.asset_path(name)               # file from the .vgxplugin package
#   storage  (per-plugin persistent dict, auto-saved to storage/<plugin>.json)
#
# Permissions are granted by the C++ UI in <state-dir>/permissions.json:
#   { "greeting.py": ["messages:read", "messages:send"] }
# Without "messages:send" the plugin cannot send (PermissionError);
# without "messages:read" message handlers receive events without text
# and sender metadata.
#
# Installed .vgxplugin packages store their manifest in
# <state-dir>/packages/<id>.json and assets in <plugins>/assets/<id>/.

import argparse
import ast
import contextlib
import hashlib
import io
import json
import os
import queue
import re
import shutil
import threading
import time
import traceback
import zipfile


API_VERSION = 5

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

SETTING_TYPES = ('toggle', 'text', 'number', 'color', 'select')

MAX_PACKAGE_SIZE = 5 * 1024 * 1024
MAX_PACKAGE_FILES = 64
MAX_PACKAGE_TOTAL = 6 * 1024 * 1024
AUTO_UPDATE_INTERVAL = 3 * 3600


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


def normalize_settings_schema(values):
	result = []
	if not isinstance(values, (list, tuple)):
		return result
	for raw in values:
		if not isinstance(raw, dict):
			continue
		key = str(raw.get('key') or '').strip()
		if not key:
			continue
		ftype = str(raw.get('type') or 'text').strip().lower()
		if ftype not in SETTING_TYPES:
			ftype = 'text'
		default = raw.get('default')
		if default is None:
			default = True if ftype == 'toggle' else ''
		field = {
			'key': key,
			'type': ftype,
			'title': str(raw.get('title') or key),
			'description': str(raw.get('description') or ''),
			'placeholder': str(raw.get('placeholder') or ''),
			'default': default,
		}
		if ftype == 'select':
			options = []
			for opt in (raw.get('options') or []):
				if isinstance(opt, dict):
					value = str(opt.get('value', opt.get('title', '')))
					title = str(opt.get('title', opt.get('value', '')))
					options.append({'value': value, 'title': title})
				else:
					options.append({'value': str(opt), 'title': str(opt)})
			field['options'] = options
		result.append(field)
	return result


def coerce_setting(field, value):
	ftype = field.get('type', 'text')
	if ftype == 'toggle':
		if isinstance(value, bool):
			return value
		if isinstance(value, (int, float)):
			return bool(value)
		return str(value).strip().lower() in ('1', 'true', 'yes', 'on', 'да')
	if ftype == 'number':
		try:
			number = float(value)
			return int(number) if number.is_integer() else number
		except Exception:
			try:
				return float(field.get('default', 0))
			except Exception:
				return 0
	if value is None:
		return ''
	return str(value)


def normalize_dialog_fields(fields):
	result = []
	if not isinstance(fields, (list, tuple)):
		return result
	for index, raw in enumerate(fields):
		if isinstance(raw, dict):
			key = str(raw.get('key') or ('field%d' % (index + 1)))
			result.append({
				'key': key,
				'title': str(raw.get('title') or key),
				'placeholder': str(raw.get('placeholder') or ''),
				'default': '' if raw.get('default') is None else str(raw.get('default')),
			})
		else:
			title = str(raw)
			result.append({
				'key': 'field%d' % (index + 1),
				'title': title,
				'placeholder': title,
				'default': '',
			})
	return result


def version_tuple(value):
	parts = re.findall(r'\d+', str(value or ''))
	return tuple(int(x) for x in parts[:4]) if parts else (0,)


def version_newer(candidate, current):
	left = version_tuple(candidate)
	right = version_tuple(current)
	size = max(len(left), len(right))
	left = left + (0,) * (size - len(left))
	right = right + (0,) * (size - len(right))
	return left > right


def next_daily_time(at, now=None):
	now = time.time() if now is None else now
	match = re.match(r'^\s*(\d{1,2}):(\d{2})\s*$', str(at))
	if not match:
		raise ValueError('время должно быть в формате HH:MM')
	hour = int(match.group(1))
	minute = int(match.group(2))
	if hour > 23 or minute > 59:
		raise ValueError('время должно быть в формате HH:MM')
	local = time.localtime(now)
	candidate = time.mktime((
		local.tm_year, local.tm_mon, local.tm_mday,
		hour, minute, 0, 0, 0, -1))
	if candidate <= now:
		candidate = time.mktime((
			local.tm_year, local.tm_mon, local.tm_mday + 1,
			hour, minute, 0, 0, 0, -1))
	return candidate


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
		self._settings_handlers = []
		self._events = {}
		self._commands = []
		self._menus = []
		self._timers = []
		self._timer_counter = 0
		self._triggers = {}
		self._farm = None

	@property
	def stem(self):
		name = self.plugin_name
		return name[:-3] if name.endswith('.py') else name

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
	def settings(self):
		return list(self.host.settings_schema(self.plugin_name))

	def setting(self, key, default=None):
		values = self.host.effective_settings(self.plugin_name)
		return values.get(str(key), default)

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
		name = str(event)
		if name == 'message':
			if handler not in self.message_handlers:
				self.message_handlers.append(handler)
		elif name == 'item':
			if handler not in self.item_handlers:
				self.item_handlers.append(handler)
		elif name == 'settings':
			if handler not in self._settings_handlers:
				self._settings_handlers.append(handler)
		else:
			handlers = self._events.setdefault(name, [])
			if handler not in handlers:
				handlers.append(handler)
		return handler

	def emit(self, name, data=None, **kwargs):
		"""Send a custom event to every loaded plugin (including this one)."""
		event = {
			'type': str(name),
			'plugin': self.plugin_name,
		}
		if isinstance(data, dict):
			event.update(data)
		elif data is not None:
			event['data'] = data
		event.update(kwargs)
		self.host.plugin_emit(self.plugin_name, str(name), event)

	def _register_timer(self, timer, handler):
		self._timer_counter += 1
		timer['id'] = self._timer_counter
		timer['handler'] = handler
		timer.setdefault('name', getattr(handler, '__name__', 'timer'))
		timer.setdefault('count', 0)
		self._timers.append(timer)
		return handler

	def every(self, seconds, handler=None, name=None):
		"""Call handler(event) every `seconds` seconds."""
		interval = max(0.2, float(seconds))

		def register(fn):
			return self._register_timer({
				'name': str(name or getattr(fn, '__name__', 'timer')),
				'every': interval,
				'once': False,
				'daily': None,
				'next': time.time() + interval,
			}, fn)

		if handler is not None:
			return register(handler)
		return register

	def after(self, seconds, handler=None, name=None):
		"""Call handler(event) once after `seconds` seconds."""
		delay = max(0.1, float(seconds))

		def register(fn):
			return self._register_timer({
				'name': str(name or getattr(fn, '__name__', 'timer')),
				'every': None,
				'once': True,
				'daily': None,
				'next': time.time() + delay,
			}, fn)

		if handler is not None:
			return register(handler)
		return register

	def daily(self, at, handler=None, name=None):
		"""Call handler(event) every day at local time 'HH:MM'."""
		next_run = next_daily_time(at)

		def register(fn):
			return self._register_timer({
				'name': str(name or getattr(fn, '__name__', 'daily')),
				'every': None,
				'once': False,
				'daily': str(at),
				'next': next_run,
			}, fn)

		if handler is not None:
			return register(handler)
		return register

	def schedule(self, when, handler=None, name=None):
		"""Schedule helper: number = every N seconds, 'HH:MM' = daily."""
		if isinstance(when, (int, float)):
			return self.every(when, handler, name)
		text = str(when).strip()
		if re.match(r'^\d{1,2}:\d{2}$', text):
			return self.daily(text, handler, name)
		seconds = float(text)
		return self.every(seconds, handler, name)

	def asset_path(self, name):
		"""Absolute path to a file shipped inside the .vgxplugin package."""
		self.require('files:plugin')
		clean = str(name).replace('\\', '/').strip('/')
		parts = [part for part in clean.split('/') if part]
		if (
			not parts
			or any(part in ('.', '..') or part.startswith('.') for part in parts)
		):
			raise ValueError('некорректный путь к ресурсу плагина')
		base = os.path.abspath(
			os.path.join(self.host.plugins_dir, 'assets', self.stem))
		path = os.path.abspath(os.path.join(base, *parts))
		if not path.startswith(base + os.sep):
			raise ValueError('некорректный путь к ресурсу плагина')
		if not os.path.isfile(path):
			raise FileNotFoundError('ресурс плагина не найден: %s' % name)
		return path

	def menu(self, title, handler=None, scope='message'):
		"""Add an item to the message context menu (needs the `ui` permission).

		@vgx.menu('Перевести')
		def translate(event): ...

		or: vgx.menu('Перевести', translate)
		"""
		if callable(title):
			handler = title
			title = getattr(handler, '__name__', 'menu')

		def register(fn):
			self.require('ui')
			item_id = 'menu_%d' % (len(self._menus) + 1)
			self._menus.append({
				'id': item_id,
				'scope': str(scope),
				'title': str(title),
				'handler': fn,
			})
			return fn

		if handler is not None:
			return register(handler)
		return register

	def dialog(self, title, fields=None, handler=None):
		"""Show an input dialog and call `handler(values)` with field values.

		`values` is a dict keyed by field keys, or None if the dialog was
		canceled. Needs the `ui` permission. Can also be used as a decorator.
		"""
		normalized = normalize_dialog_fields(fields)

		def show(fn):
			self.require('ui')
			self.host.request_dialog(
				self.plugin_name,
				str(title),
				normalized,
				fn)
			return fn

		if handler is not None:
			return show(handler)
		return show

	def toast(self, text):
		"""Show a toast notification in the client (needs the `ui` permission)."""
		self.require('ui')
		self.host.write_ui_request({
			'type': 'toast',
			'plugin': self.plugin_name,
			'text': str(text),
		})

	def notify(self, title, text=None):
		"""Alias for toast(): joins title and text into one notification."""
		message = str(title) if text is None else '%s\n%s' % (title, text)
		self.toast(message)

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

	def _action(self, payload):
		self.require('messages:send')
		self.host.write_request(self.plugin_name, payload)

	def send(self, chat_id, text, reply_to=None):
		payload = {
			'action': 'send',
			'chat_id': chat_id,
			'text': str(text),
		}
		if reply_to is not None:
			payload['reply_to'] = int(reply_to)
		self._action(payload)

	def send_file(self, chat_id, path, caption='', reply_to=None):
		payload = {
			'action': 'send_file',
			'chat_id': chat_id,
			'path': str(path),
			'caption': str(caption or ''),
		}
		if reply_to is not None:
			payload['reply_to'] = int(reply_to)
		self._action(payload)

	def edit(self, chat_id, message_id, text):
		self._action({
			'action': 'edit',
			'chat_id': chat_id,
			'message_id': int(message_id),
			'text': str(text),
		})

	def delete(self, chat_id, message_id):
		self._action({
			'action': 'delete',
			'chat_id': chat_id,
			'message_id': int(message_id),
		})

	def forward(self, chat_id, message_id, to_chat_id):
		self._action({
			'action': 'forward',
			'chat_id': chat_id,
			'message_id': int(message_id),
			'to_chat_id': to_chat_id,
		})

	def react(self, chat_id, message_id, emoji):
		self._action({
			'action': 'react',
			'chat_id': chat_id,
			'message_id': int(message_id),
			'emoji': str(emoji),
		})

	def mark_read(self, chat_id, message_id):
		self._action({
			'action': 'mark_read',
			'chat_id': chat_id,
			'message_id': int(message_id),
		})

	def reply(self, event, text):
		self.require('messages:send')
		chat_id = event.get('chat_id') if isinstance(event, dict) else None
		if chat_id is not None:
			self.send(chat_id, text, reply_to=event.get('message_id'))

	def log(self, text):
		self.host.write_log('[plugin:%s] %s' % (self.plugin_name, text))

	def scrub_event(self, event):
		"""Hide text and sender data from plugins without messages:read."""
		if self.has_permission('messages:read'):
			return event
		allowed = (
			'type', 'chat_id', 'item_id', 'message_id', 'is_channel',
			'chat_type', 'command', 'name', 'plugin')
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
		self.packages_dir = os.path.join(self.state_dir, 'packages')
		self.seen_events = set()
		self.counter = 0
		self.dialog_counter = 0
		self.pending_dialogs = {}
		self.loaded = {}
		self.files = {}
		self.disabled = set()
		self.permissions = {}
		self.last_status = None
		self.emit_depth = 0
		self.update_results = queue.Queue()
		self.next_auto_update = time.time() + 20

	def write_log(self, text):
		if self.log:
			try:
				with open(self.log, 'a', encoding='utf-8') as f:
					f.write('%s %s\n' % (time.strftime('%H:%M:%S'), text))
			except OSError:
				pass

	def record_error(self, plugin_name, context, exc=None):
		detail = traceback.format_exc() if exc is not None else str(context)
		detail = detail.strip()
		record = self.loaded.get(plugin_name) or self.files.get(plugin_name)
		if record is not None:
			record['errors'] = int(record.get('errors', 0)) + 1
			record['last_error'] = '%s: %s' % (context, detail)
			record['last_error_time'] = int(time.time())
		self.write_log('[plugin error] %s: %s: %s' % (
			plugin_name, context, detail.replace('\n', ' | ')))

	def call_handlers(self, plugin_name, handlers, payload, context):
		for handler in list(handlers):
			try:
				handler(payload)
			except BaseException as exc:
				if isinstance(exc, KeyboardInterrupt):
					raise
				self.record_error(plugin_name, context, exc)

	# -- requests to C++ ----------------------------------------------------

	def write_request(self, plugin_name, payload):
		self.counter += 1
		try:
			os.makedirs(self.send_dir, exist_ok=True)
			path = os.path.join(
				self.send_dir,
				'req_%d_%d.json' % (os.getpid(), self.counter))
			data = dict(payload)
			data['plugin'] = plugin_name
			tmp = path + '.tmp'
			with open(tmp, 'w', encoding='utf-8') as f:
				json.dump(data, f, ensure_ascii=False)
				f.write('\n')
			os.replace(tmp, path)
			self.write_log('[audit] %s: %s %s' % (
				plugin_name,
				data.get('action') or 'send',
				json.dumps({k: v for k, v in data.items()
					if k not in ('plugin', 'action', 'text')},
					ensure_ascii=False)))
		except OSError as exc:
			self.write_log('[host error] request: %s' % exc)

	def write_send_request(self, plugin_name, chat_id, text):
		self.write_request(plugin_name, {
			'action': 'send',
			'chat_id': chat_id,
			'text': text,
		})

	def write_ui_request(self, payload):
		self.counter += 1
		path = os.path.join(
			self.send_dir,
			'ui_%d_%d.json' % (os.getpid(), self.counter))
		try:
			os.makedirs(self.send_dir, exist_ok=True)
			tmp = path + '.tmp'
			with open(tmp, 'w', encoding='utf-8') as f:
				json.dump(payload, f, ensure_ascii=False)
			os.replace(tmp, path)
		except OSError as exc:
			self.write_log('[host error] ui request: %s' % exc)

	def ui_result(self, title, text):
		self.write_ui_request({
			'type': 'result',
			'title': str(title),
			'text': str(text),
		})

	def request_dialog(self, plugin_name, title, fields, callback):
		self.dialog_counter += 1
		dialog_id = self.dialog_counter
		self.pending_dialogs[(plugin_name, dialog_id)] = callback
		self.write_ui_request({
			'type': 'dialog',
			'plugin': plugin_name,
			'id': dialog_id,
			'title': title,
			'fields': fields,
		})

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

	# -- plugin settings -----------------------------------------------------

	def settings_path(self, plugin_name):
		stem = plugin_name[:-3] if plugin_name.endswith('.py') else plugin_name
		return os.path.join(self.state_dir, 'settings', stem + '.json')

	def settings_schema(self, plugin_name):
		record = self.files.get(plugin_name)
		if record is None:
			record = self.loaded.get(plugin_name)
		if record is None:
			return []
		return record.get('meta', {}).get('settings', [])

	def read_setting_file(self, plugin_name):
		try:
			with open(self.settings_path(plugin_name), 'r', encoding='utf-8') as f:
				data = json.load(f)
			if isinstance(data, dict):
				return data
		except Exception:
			pass
		return {}

	def effective_settings(self, plugin_name):
		schema = self.settings_schema(plugin_name)
		stored = self.read_setting_file(plugin_name)
		result = {}
		for field in schema:
			key = field.get('key')
			if not key:
				continue
			if key in stored:
				result[key] = coerce_setting(field, stored[key])
			else:
				result[key] = coerce_setting(field, field.get('default'))
		for key, value in stored.items():
			if key not in result:
				result[key] = value
		return result

	def save_setting(self, plugin_name, key, value):
		schema = self.settings_schema(plugin_name)
		field = None
		for item in schema:
			if item.get('key') == key:
				field = item
				break
		if field is None:
			self.write_log('[settings] %s: unknown key %s' % (plugin_name, key))
			return False
		coerced = coerce_setting(field, value)
		stored = self.read_setting_file(plugin_name)
		stored[key] = coerced
		path = self.settings_path(plugin_name)
		try:
			os.makedirs(os.path.dirname(path), exist_ok=True)
			tmp = path + '.tmp'
			with open(tmp, 'w', encoding='utf-8') as f:
				json.dump(stored, f, ensure_ascii=False, indent=2)
			os.replace(tmp, path)
		except OSError as exc:
			self.write_log('[settings] %s: save failed: %s' % (plugin_name, exc))
			return False
		record = self.loaded.get(plugin_name)
		api = record.get('api') if record and record.get('loaded') else None
		if api is not None:
			payload = {
				'type': 'settings',
				'key': key,
				'value': coerced,
				'values': self.effective_settings(plugin_name),
			}
			self.call_handlers(
				plugin_name,
				api._settings_handlers,
				payload,
				'settings %s' % key)
		return True

	def scan_setting_requests(self):
		try:
			names = os.listdir(self.send_dir)
		except OSError:
			return
		for name in sorted(names):
			if not (name.startswith('setting_') and name.endswith('.json')):
				continue
			path = os.path.join(self.send_dir, name)
			try:
				with open(path, 'r', encoding='utf-8') as f:
					data = json.load(f)
			except Exception:
				self._remove_event(path)
				continue
			self._remove_event(path)
			self.save_setting(
				str(data.get('plugin') or ''),
				str(data.get('key') or ''),
				data.get('value'))

	def scan_ui_responses(self):
		try:
			names = os.listdir(self.send_dir)
		except OSError:
			return
		for name in sorted(names):
			if not (name.startswith('resp_') and name.endswith('.json')):
				continue
			path = os.path.join(self.send_dir, name)
			try:
				with open(path, 'r', encoding='utf-8') as f:
					data = json.load(f)
			except Exception:
				self._remove_event(path)
				continue
			self._remove_event(path)
			plugin = data.get('plugin')
			dialog_id = data.get('id')
			callback = self.pending_dialogs.pop((plugin, dialog_id), None)
			if callback is None:
				continue
			payload = None if data.get('canceled') else dict(
				data.get('values') or {})
			self.call_handlers(
				str(plugin),
				[callback],
				payload,
				'dialog %s' % dialog_id)

	# -- event processing ---------------------------------------------------

	def scan_events(self):
		try:
			names = os.listdir(self.events_dir)
		except OSError:
			return
		def sort_key(name):
			try:
				return (os.path.getmtime(
					os.path.join(self.events_dir, name)), name)
			except OSError:
				return (0, name)
		for name in sorted(names, key=sort_key):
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
			try:
				self.handle_event(event)
			except BaseException as exc:
				if isinstance(exc, KeyboardInterrupt):
					raise
				self.write_log('[host event error] %s: %s' % (
					name, traceback.format_exc()))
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
		if etype == 'menu':
			self.handle_menu(event)
			return
		if etype == 'repl':
			self.handle_repl(event)
			return
		if etype == 'install_package':
			self.install_package_file(
				str(event.get('path') or ''),
				manual=True)
			return
		if etype == 'check_update':
			self.schedule_update_check(
				event.get('plugin'),
				manual=True)
			return
		if etype == 'message':
			self.handle_message_event(event)
			return
		if etype == 'item':
			for name in sorted(self.loaded.keys()):
				record = self.loaded[name]
				api = record.get('api') if record.get('loaded') else None
				if api is None or not api.item_handlers:
					continue
				payload = api.scrub_event(event)
				self.call_handlers(
					name,
					api.item_handlers,
					payload,
					'item handler')
			return
		if etype in (
				'edit', 'delete', 'reaction', 'chat_open', 'chat_close',
				'notification'):
			self.dispatch_event(str(etype), event, scrub=True)
			return
		if etype in ('shutdown',):
			self.dispatch_event('shutdown', event, scrub=False)
			return
		self.dispatch_event(str(etype), event, scrub=False)

	def handle_message_event(self, event):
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
					except BaseException as exc:
						if isinstance(exc, KeyboardInterrupt):
							raise
						self.record_error(name, 'trigger', exc)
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
			except BaseException as exc:
				if isinstance(exc, KeyboardInterrupt):
					raise
				self.record_error(farm_api.plugin_name, 'farm', exc)
		for name in sorted(self.loaded.keys()):
			record = self.loaded[name]
			api = record.get('api') if record.get('loaded') else None
			if api is None or not api.message_handlers:
				continue
			payload = api.scrub_event(event)
			self.call_handlers(
				name,
				api.message_handlers,
				payload,
				'message handler')
		if event.get('is_outgoing') and text.startswith('/'):
			head = text.split(None, 1)
			command = head[0][1:].split('@', 1)[0].lower()
			args = head[1] if len(head) > 1 else ''
			payload = dict(event)
			payload['type'] = 'typed_command'
			payload['command'] = command
			payload['args'] = args
			self.dispatch_event(
				'typed_command',
				payload,
				scrub=True)

	def dispatch_event(self, etype, event, scrub=False):
		if self.emit_depth > 16:
			self.write_log('[event] recursion limit for %s' % etype)
			return
		self.emit_depth += 1
		try:
			for name in sorted(self.loaded.keys()):
				record = self.loaded[name]
				api = record.get('api') if record.get('loaded') else None
				if api is None:
					continue
				handlers = api._events.get(etype)
				if not handlers:
					continue
				payload = api.scrub_event(event) if scrub else event
				self.call_handlers(
					name,
					handlers,
					payload,
					'event %s' % etype)
		finally:
			self.emit_depth -= 1

	def plugin_emit(self, source, name, event):
		self.dispatch_event(name, event, scrub=False)

	def run_timers(self):
		now = time.time()
		for name in sorted(self.loaded.keys()):
			record = self.loaded[name]
			api = record.get('api') if record.get('loaded') else None
			if api is None or not api._timers:
				continue
			for timer in list(api._timers):
				if now < timer.get('next', 0):
					continue
				if timer.get('once'):
					try:
						api._timers.remove(timer)
					except ValueError:
						pass
				elif timer.get('daily'):
					try:
						timer['next'] = next_daily_time(
							timer['daily'], now + 1)
					except Exception:
						timer['next'] = now + 3600
				else:
					timer['next'] = now + float(timer.get('every') or 1)
				timer['count'] = int(timer.get('count', 0)) + 1
				payload = {
					'type': 'timer',
					'plugin': name,
					'name': timer.get('name', 'timer'),
					'count': timer['count'],
					'date': int(now),
				}
				self.call_handlers(
					name,
					[timer['handler']],
					payload,
					'timer %s' % timer.get('name', 'timer'))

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
				self.call_handlers(
					str(plugin),
					[command['handler']],
					event,
					'command %s' % name)
				return
		self.write_log('[action] unknown command: %s/%s' % (plugin, name))

	def handle_menu(self, event):
		plugin = event.get('plugin')
		item_id = event.get('item')
		record = self.loaded.get(plugin)
		api = record.get('api') if record and record.get('loaded') else None
		if not api:
			self.write_log('[menu] plugin not loaded: %s' % plugin)
			return
		for item in api._menus:
			if item['id'] == item_id:
				payload = api.scrub_event(event)
				payload['type'] = 'menu'
				self.call_handlers(
					str(plugin),
					[item['handler']],
					payload,
					'menu %s' % item_id)
				return
		self.write_log('[menu] unknown item: %s/%s' % (plugin, item_id))

	def handle_repl(self, event):
		plugin = event.get('plugin')
		code = str(event.get('code') or '')
		record = self.loaded.get(plugin)
		api = record.get('api') if record and record.get('loaded') else None
		if not api:
			self.ui_result('Консоль', 'Плагин не загружен: %s' % plugin)
			return
		if not code.strip():
			self.ui_result('Консоль: %s' % plugin, '(пустой код)')
			return
		if len(code) > 16000:
			self.ui_result('Консоль: %s' % plugin, 'Слишком длинный код')
			return
		namespace = record.get('namespace') or {}
		stdout = io.StringIO()
		stderr = io.StringIO()
		error = ''
		try:
			with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
				try:
					value = eval(compile(code, '<plugin console>', 'eval'), namespace)
					if value is not None:
						print(repr(value))
				except SyntaxError:
					exec(compile(code, '<plugin console>', 'exec'), namespace)
		except BaseException as exc:
			if isinstance(exc, KeyboardInterrupt):
				raise
			error = traceback.format_exc()
		parts = []
		out = stdout.getvalue()
		err = stderr.getvalue()
		if out:
			parts.append(out.rstrip())
		if err:
			parts.append('stderr:\n' + err.rstrip())
		if error:
			parts.append(error.rstrip())
		if not parts:
			parts.append('(пусто)')
		self.write_log('[repl] %s: %s' % (
			plugin, code.replace('\n', ' ')[:200]))
		self.ui_result('Консоль: %s' % plugin, '\n'.join(parts))

	# -- packages and updates ------------------------------------------------

	def safe_arc_name(self, name):
		text = str(name).replace('\\', '/')
		if not text or text.startswith('/') or ':' in text or '\x00' in text:
			return None
		parts = text.split('/')
		if any(part in ('', '.', '..') for part in parts):
			return None
		for part in parts:
			if not re.match(r'^[A-Za-z0-9_.\- ]+$', part):
				return None
		return text

	def package_fail(self, message, manual=True, silent=False):
		self.write_log('[package] failed: %s' % message)
		if manual and not silent:
			self.write_ui_request({
				'type': 'toast',
				'plugin': 'host',
				'text': 'Не удалось установить плагин: %s' % message,
			})

	def install_package_file(self, path, manual=True):
		try:
			if not path or not os.path.isfile(path):
				raise ValueError('файл пакета не найден')
			size = os.path.getsize(path)
			if size <= 0 or size > MAX_PACKAGE_SIZE:
				raise ValueError('некорректный размер пакета')
			with open(path, 'rb') as f:
				data = f.read(MAX_PACKAGE_SIZE + 1)
			if len(data) > MAX_PACKAGE_SIZE:
				raise ValueError('некорректный размер пакета')
			default_id = os.path.splitext(os.path.basename(path))[0]
			return self.install_package_bytes(
				data,
				default_id=default_id,
				manual=manual)
		except Exception as exc:
			self.package_fail(str(exc), manual)
			return False

	def install_package_bytes(
			self,
			data,
			default_id=None,
			expected_id=None,
			remote_manifest=None,
			manual=True,
			silent=False):
		try:
			result = self._install_package(
				data,
				default_id=default_id,
				expected_id=expected_id,
				remote_manifest=remote_manifest)
		except Exception as exc:
			self.package_fail(str(exc), manual, silent=silent)
			return False
		self.scan_plugins()
		if manual and not silent:
			self.write_ui_request({
				'type': 'toast',
				'plugin': 'host',
				'text': 'Плагин %s установлен (v%s)' % (
					result['name'], result.get('version', '')),
			})
		return True

	def _install_package(
			self,
			data,
			default_id=None,
			expected_id=None,
			remote_manifest=None):
		if not data or len(data) > MAX_PACKAGE_SIZE:
			raise ValueError('некорректный размер пакета')
		digest = hashlib.sha256(data).hexdigest()
		try:
			archive = zipfile.ZipFile(io.BytesIO(data))
		except Exception:
			raise ValueError('файл не является zip-архивом .vgxplugin')
		files = {}
		with archive:
			infos = archive.infolist()
			if len(infos) > MAX_PACKAGE_FILES:
				raise ValueError('слишком много файлов в пакете')
			total = 0
			for info in infos:
				if info.is_dir():
					continue
				clean = self.safe_arc_name(info.filename)
				if clean is None:
					raise ValueError(
						'недопустимый путь в пакете: %s' % info.filename)
				if info.file_size > 2 * 1024 * 1024:
					raise ValueError('файл пакета слишком большой')
				total += info.file_size
				if total > MAX_PACKAGE_TOTAL:
					raise ValueError('пакет слишком большой в распакованном виде')
				files[clean] = archive.read(info)
		if 'manifest.json' not in files:
			raise ValueError('в пакете нет manifest.json')
		if 'plugin.py' not in files:
			raise ValueError('в пакете нет plugin.py')
		try:
			manifest = json.loads(files['manifest.json'].decode('utf-8'))
		except Exception:
			raise ValueError('некорректный manifest.json')
		if not isinstance(manifest, dict):
			raise ValueError('некорректный manifest.json')
		plugin_id = str(
			expected_id or manifest.get('id') or default_id or '').strip()
		if not re.match(r'^[A-Za-z0-9_-]{1,64}$', plugin_id):
			raise ValueError('некорректный id плагина')
		if remote_manifest is not None:
			expected_hash = str(
				remote_manifest.get('sha256')
				or manifest.get('sha256')
				or '').strip().lower()
			if not expected_hash:
				raise ValueError('в манифесте обновления нет sha256')
			if expected_hash != digest:
				raise ValueError('sha256 пакета не совпадает')
		plugin_source = files['plugin.py'].decode('utf-8')
		manifest = dict(manifest)
		manifest['id'] = plugin_id
		manifest['sha256'] = digest
		if not manifest.get('name'):
			manifest['name'] = plugin_id
		if not manifest.get('version'):
			manifest['version'] = '1.0'
		os.makedirs(self.plugins_dir, exist_ok=True)
		target = os.path.join(self.plugins_dir, plugin_id + '.py')
		tmp = target + '.tmp'
		with open(tmp, 'w', encoding='utf-8') as f:
			f.write(plugin_source)
		os.replace(tmp, target)
		assets_base = os.path.join(self.plugins_dir, 'assets', plugin_id)
		if os.path.isdir(assets_base):
			shutil.rmtree(assets_base, ignore_errors=True)
		for name, content in files.items():
			if name in ('manifest.json', 'plugin.py'):
				continue
			relative = name[len('assets/'):] if name.startswith(
				'assets/') else name
			if not relative or '..' in relative.split('/'):
				continue
			base_abs = os.path.abspath(assets_base)
			dest = os.path.abspath(
				os.path.join(base_abs, *relative.split('/')))
			if not dest.startswith(base_abs + os.sep):
				raise ValueError('недопустимый путь в пакете')
			os.makedirs(os.path.dirname(dest), exist_ok=True)
			with open(dest, 'wb') as f:
				f.write(content)
		os.makedirs(self.packages_dir, exist_ok=True)
		manifest_path = os.path.join(self.packages_dir, plugin_id + '.json')
		tmp = manifest_path + '.tmp'
		with open(tmp, 'w', encoding='utf-8') as f:
			json.dump(manifest, f, ensure_ascii=False, indent=2)
		os.replace(tmp, manifest_path)
		self.write_log('[package] installed %s v%s sha256=%s' % (
			plugin_id, manifest.get('version', ''), digest[:16]))
		record = self.loaded.get(plugin_id + '.py')
		if record is not None:
			record['settled'] = False
		return {
			'id': plugin_id,
			'file': plugin_id + '.py',
			'name': manifest.get('name', plugin_id),
			'version': manifest.get('version', ''),
			'sha256': digest,
		}

	def plugin_update_candidates(self, only=None):
		result = []
		token = str(only or '').strip()
		for name in sorted(self.files.keys()):
			record = self.files[name]
			meta = record.get('meta', {})
			url = str(meta.get('update_url') or '').strip()
			if not url:
				continue
			if token:
				stem = name[:-3] if name.endswith('.py') else name
				if token not in (name, stem, meta.get('id'), meta.get('name')):
					continue
			result.append((
				name,
				url,
				str(meta.get('version') or ''),
				meta.get('name') or name))
		return result

	def schedule_update_check(self, plugin=None, manual=False):
		candidates = self.plugin_update_candidates(plugin)
		if not candidates:
			if manual:
				text = ('У плагина не указан update_url'
					if plugin else 'Нет плагинов с update_url')
				self.write_ui_request({
					'type': 'toast',
					'plugin': 'host',
					'text': text,
				})
			return
		thread = threading.Thread(
			target=self._update_worker,
			args=(candidates, manual),
			daemon=True)
		thread.start()

	def _update_worker(self, candidates, manual):
		try:
			import urllib.request
		except Exception as exc:
			self.update_results.put({
				'kind': 'error',
				'plugin': 'host',
				'error': str(exc),
				'manual': manual,
			})
			return
		for name, url, version, title in candidates:
			try:
				if not url.lower().startswith(('https://', 'http://')):
					raise ValueError('некорректная ссылка update_url')
				request = urllib.request.Request(
					url,
					headers={
						'User-Agent': 'VgxGram/%d' % API_VERSION,
						'Cache-Control': 'no-cache',
					})
				with urllib.request.urlopen(request, timeout=8) as response:
					raw = response.read(256 * 1024 + 1)
				if len(raw) > 256 * 1024:
					raise ValueError('манифест обновления слишком большой')
				remote = json.loads(raw.decode('utf-8'))
				if not isinstance(remote, dict):
					raise ValueError('некорректный манифест обновления')
				remote_version = str(remote.get('version') or '').strip()
				if not remote_version:
					raise ValueError('в манифесте обновления нет version')
				if not version_newer(remote_version, version):
					self.update_results.put({
						'kind': 'no_update',
						'plugin': name,
						'name': remote.get('name') or title,
						'version': version or remote_version,
						'manual': manual,
					})
					continue
				download = str(
					remote.get('download_url')
					or remote.get('url')
					or remote.get('package_url')
					or '').strip()
				if not download.lower().startswith(('https://', 'http://')):
					raise ValueError('некорректная ссылка на обновление')
				request = urllib.request.Request(
					download,
					headers={'User-Agent': 'VgxGram/%d' % API_VERSION})
				with urllib.request.urlopen(request, timeout=15) as response:
					data = response.read(MAX_PACKAGE_SIZE + 1)
				if len(data) > MAX_PACKAGE_SIZE:
					raise ValueError('пакет обновления слишком большой')
				self.update_results.put({
					'kind': 'install',
					'plugin': name,
					'data': data,
					'remote': remote,
					'manual': manual,
				})
			except Exception as exc:
				self.update_results.put({
					'kind': 'error',
					'plugin': name,
					'error': str(exc),
					'manual': manual,
				})

	def process_update_results(self):
		while True:
			try:
				item = self.update_results.get_nowait()
			except queue.Empty:
				break
			kind = item.get('kind')
			plugin = item.get('plugin')
			manual = bool(item.get('manual'))
			if kind == 'install':
				expected = plugin[:-3] if str(plugin).endswith('.py') else plugin
				remote = item.get('remote') or {}
				ok = self.install_package_bytes(
					item.get('data') or b'',
					expected_id=expected,
					remote_manifest=remote,
					manual=manual,
					silent=not manual)
				if ok:
					self.write_ui_request({
						'type': 'toast',
						'plugin': 'host',
						'text': 'Плагин %s обновлён до v%s' % (
							plugin, remote.get('version', '')),
					})
			elif kind == 'no_update':
				if manual:
					self.write_ui_request({
						'type': 'toast',
						'plugin': 'host',
						'text': 'Обновлений нет: %s v%s' % (
							item.get('name') or plugin,
							item.get('version') or ''),
					})
			elif kind == 'error':
				self.write_log('[update] %s: %s' % (
					plugin, item.get('error')))
				if manual:
					self.write_ui_request({
						'type': 'toast',
						'plugin': 'host',
						'text': 'Ошибка проверки обновлений: %s' % (
							item.get('error') or 'неизвестно'),
					})

	def maybe_auto_update(self):
		now = time.time()
		if now < self.next_auto_update:
			return
		self.next_auto_update = now + AUTO_UPDATE_INTERVAL
		if self.plugin_update_candidates(None):
			self.schedule_update_check(None, manual=False)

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
		current = sorted(
			name for name in names
			if name.endswith('.py') and not name.startswith('_'))
		order, dep_errors, metas = self.dependency_plan(current)
		for name in current:
			if name in self.disabled:
				self.unload_plugin(name)
				self.files[name] = self.read_meta_only(name)
		for name in order:
			meta = metas.get(name) or self.read_meta(name)
			if name in dep_errors:
				self.unload_plugin(name)
				self.store_failed(
					name,
					self.read_source(name),
					meta,
					self.granted_for(name),
					dep_errors[name])
				continue
			failed_dep = None
			for raw in (meta.get('requires') or []):
				dependency = self.resolve_requirement(raw, current, metas)
				if dependency and dependency != name:
					record = self.loaded.get(dependency)
					if record is None or not record.get('loaded'):
						failed_dep = dependency
						break
			if failed_dep:
				self.unload_plugin(name)
				self.store_failed(
					name,
					self.read_source(name),
					meta,
					self.granted_for(name),
					'зависимость %s не загружена' % failed_dep)
				continue
			self.load_or_reload(name, meta=meta)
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

	def read_package_manifest(self, name):
		stem = name[:-3] if name.endswith('.py') else name
		path = os.path.join(self.packages_dir, stem + '.json')
		try:
			with open(path, 'r', encoding='utf-8') as f:
				data = json.load(f)
			if isinstance(data, dict):
				return data
		except Exception:
			pass
		return None

	def merge_manifest(self, meta, manifest):
		if not isinstance(manifest, dict):
			return meta
		for key in (
				'name', 'version', 'author', 'description',
				'update_url', 'icon', 'id', 'sha256'):
			if manifest.get(key) not in (None, ''):
				meta[key] = str(manifest.get(key))
		if 'permissions' in manifest:
			meta['permissions'] = normalize_permissions(
				manifest.get('permissions'))
		if 'settings' in manifest:
			meta['settings'] = normalize_settings_schema(
				manifest.get('settings'))
		if 'requires' in manifest:
			raw = manifest.get('requires')
			if isinstance(raw, (list, tuple)):
				meta['requires'] = [str(x) for x in raw if str(x).strip()]
			else:
				meta['requires'] = []
		if 'api_version' in manifest:
			try:
				meta['api_version'] = int(manifest.get('api_version'))
			except Exception:
				meta['api_version'] = manifest.get('api_version')
		return meta

	def read_meta(self, name):
		source = self.read_source(name)
		meta = self.default_meta(name)
		if source:
			meta.update(self.extract_meta(source, name))
		manifest = self.read_package_manifest(name)
		if manifest:
			meta = self.merge_manifest(meta, manifest)
		return meta

	def read_meta_only(self, name):
		"""Read manifest of a disabled plugin without executing it."""
		source = self.read_source(name)
		meta = self.read_meta(name)
		return {
			'source': source,
			'meta': meta,
			'loaded': False,
			'error': '',
			'commands': [],
			'api': None,
			'granted': self.granted_for(name),
			'errors': 0,
			'last_error': '',
			'settled': False,
		}

	def default_meta(self, name):
		stem = name[:-3] if name.endswith('.py') else name
		return {
			'id': stem,
			'name': stem,
			'version': '',
			'author': '',
			'description': '',
			'permissions': list(LEGACY_PERMISSIONS),
			'settings': [],
			'requires': [],
			'api_version': 1,
			'update_url': '',
			'icon': '',
			'sha256': '',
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
					for key in (
							'name', 'version', 'author', 'description',
							'update_url', 'icon', 'id', 'sha256'):
						if raw.get(key):
							meta[key] = str(raw.get(key))
					if 'permissions' in raw:
						meta['permissions'] = normalize_permissions(
							raw.get('permissions'))
					else:
						# Legacy plugin without explicit permissions.
						meta['permissions'] = list(LEGACY_PERMISSIONS)
					if 'settings' in raw:
						meta['settings'] = normalize_settings_schema(
							raw.get('settings'))
					else:
						meta['settings'] = []
					if 'requires' in raw:
						value = raw.get('requires')
						if isinstance(value, (list, tuple)):
							meta['requires'] = [
								str(x) for x in value if str(x).strip()]
						else:
							meta['requires'] = []
					if 'api_version' in raw:
						try:
							meta['api_version'] = int(raw.get('api_version'))
						except Exception:
							meta['api_version'] = raw.get('api_version')
		except Exception:
			pass
		return meta

	def resolve_requirement(self, raw, current, metas):
		token = str(raw or '').strip()
		if not token:
			return None
		candidate = token if token.endswith('.py') else token + '.py'
		if candidate in current:
			return candidate
		for name in current:
			meta = metas.get(name) or {}
			stem = name[:-3] if name.endswith('.py') else name
			if token in (stem, meta.get('id'), meta.get('name')):
				return name
		return None

	def dependency_plan(self, current):
		metas = {name: self.read_meta(name) for name in current}
		errors = {}
		order = []
		state = {}

		def visit(name):
			status = state.get(name, 0)
			if status == 2:
				return True
			if status == 1:
				errors[name] = 'циклическая зависимость: %s' % name
				return False
			state[name] = 1
			ok = True
			for raw in (metas[name].get('requires') or []):
				dependency = self.resolve_requirement(raw, current, metas)
				if dependency is None:
					errors[name] = 'требует плагин %s' % raw
					ok = False
					break
				if dependency == name:
					continue
				if dependency in self.disabled:
					errors[name] = 'зависимость %s выключена' % dependency
					ok = False
					break
				if not visit(dependency):
					if name not in errors:
						errors[name] = 'зависимость %s не загружена' % dependency
					ok = False
					break
			state[name] = 2
			order.append(name)
			return ok

		for name in sorted(current):
			visit(name)
		return order, errors, metas

	def store_failed(self, name, source, meta, granted, message):
		record = {
			'source': source or '',
			'meta': meta,
			'commands': [],
			'loaded': False,
			'error': str(message),
			'api': None,
			'granted': granted,
			'namespace': {},
			'errors': 0,
			'last_error': '',
			'settled': False,
		}
		self.loaded[name] = record
		self.files[name] = record

	def unload_plugin(self, name):
		record = self.loaded.pop(name, None)
		if record is None:
			return
		if record.get('loaded') and record.get('api') is not None:
			api = record['api']
			handlers = list(api._events.get('shutdown') or [])
			if handlers:
				self.call_handlers(
					name,
					handlers,
					{'type': 'shutdown', 'plugin': name},
					'shutdown')

	def load_or_reload(self, name, meta=None):
		path = os.path.join(self.plugins_dir, name)
		source = self.read_source(name)
		if source is None:
			return False
		granted = self.granted_for(name)
		if meta is None:
			meta = self.read_meta(name)
		existing = self.loaded.get(name)
		if (
			existing is not None
			and existing.get('settled')
			and existing.get('source') == source
			and existing.get('granted') == granted
			and existing.get('meta') == meta
		):
			return bool(existing.get('loaded'))
		if existing is not None:
			self.unload_plugin(name)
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
			api_version = int(meta.get('api_version') or 1)
		except Exception:
			api_version = 0
		if api_version > API_VERSION:
			error = 'требует API v%s (доступно v%d)' % (
				meta.get('api_version'), API_VERSION)
			self.write_log('[plugin load error] %s: %s' % (path, error))
		else:
			try:
				exec(compile(source, path, 'exec'), namespace)
			except BaseException as exc:
				if isinstance(exc, KeyboardInterrupt):
					raise
				error = '%s: %s' % (type(exc).__name__, exc)
				self.write_log('[plugin load error] %s: %s' % (path, error))
				self.write_log(traceback.format_exc())
		record = {
			'source': source,
			'meta': meta,
			'commands': list(api._commands) if not error else [],
			'loaded': not error,
			'error': error,
			'api': api if not error else None,
			'granted': granted,
			'namespace': namespace if not error else {},
			'errors': 0,
			'last_error': '',
			'settled': True,
		}
		self.loaded[name] = record
		self.files[name] = record
		if not error:
			handlers = list(api._events.get('startup') or [])
			if handlers:
				self.call_handlers(
					name,
					handlers,
					{'type': 'startup', 'plugin': name},
					'startup')
		return not error

	# -- status publishing --------------------------------------------------

	def build_status(self):
		plugins = []
		for name in sorted(self.files.keys()):
			record = self.files[name]
			meta = record.get('meta', {})
			loaded = bool(record.get('loaded'))
			commands = []
			menus = []
			timer_count = 0
			if loaded:
				api = record.get('api')
				if api is not None:
					for command in api._commands:
						commands.append({
							'name': command['name'],
							'title': command['title'],
						})
					for item in api._menus:
						menus.append({
							'id': item['id'],
							'scope': item['scope'],
							'title': item['title'],
						})
					timer_count = len(api._timers)
			declared = meta.get('permissions', [])
			granted = [
				perm for perm in declared
				if self.has_permission(name, perm)
			]
			plugins.append({
				'file': name,
				'id': meta.get('id', name[:-3]),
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
				'menus': menus,
				'settings': meta.get('settings', []),
				'setting_values': self.effective_settings(name),
				'requires': meta.get('requires', []),
				'api_version': meta.get('api_version', 1),
				'update_url': meta.get('update_url', ''),
				'icon': meta.get('icon', ''),
				'sha256': meta.get('sha256', ''),
				'timers': timer_count,
				'errors': int(record.get('errors', 0)),
				'last_error': record.get('last_error', ''),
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
			host.scan_setting_requests()
			host.scan_ui_responses()
			host.run_timers()
			host.process_update_results()
			host.maybe_auto_update()
			host.write_status()
		except BaseException as exc:
			if isinstance(exc, KeyboardInterrupt):
				break
			host.write_log('[host loop error] %s' % traceback.format_exc())
		time.sleep(0.2)


if __name__ == '__main__':
	main()
