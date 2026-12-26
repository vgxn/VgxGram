# VgxGram plugin host (Python plugins).
# Runs as a sidecar process: python.exe -c <bootstrap> --events-dir ... --send-dir ...
# C++ writes event JSON files into --events-dir; this host processes them
# (channel log, triggers, farm) and may write send-request files into --send-dir.

import argparse
import json
import os
import time


class PluginAPI:
	"""Shared API exposed to plugins as the global `vgx`."""

	def __init__(self, host):
		self.host = host
		self.message_handlers = []
		self.item_handlers = []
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
		if event == 'message':
			if handler not in self.message_handlers:
				self.message_handlers.append(handler)
		elif event == 'item':
			if handler not in self.item_handlers:
				self.item_handlers.append(handler)
		else:
			raise ValueError('unknown event: %s' % event)

	def send(self, chat_id, text):
		self.host.write_send_request(chat_id, text)

	def log(self, text):
		self.host.write_log('[plugin] %s' % text)


class Host:
	def __init__(self, events_dir, send_dir, plugins_dir, channel_log, log):
		self.events_dir = events_dir
		self.send_dir = send_dir
		self.plugins_dir = plugins_dir
		self.channel_log = channel_log
		self.log = log
		self.api = PluginAPI(self)
		self.seen_events = set()
		self.counter = 0
		self.loaded = {}

	def write_log(self, text):
		if self.log:
			with open(self.log, 'a', encoding='utf-8') as f:
				f.write(text + '\n')

	def write_send_request(self, chat_id, text):
		self.counter += 1
		path = os.path.join(self.send_dir, 'req_%d.json' % self.counter)
		with open(path, 'w', encoding='utf-8') as f:
			json.dump({'chat_id': chat_id, 'text': text}, f, ensure_ascii=False)
			f.write('\n')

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
				continue
			self.handle_event(event)

	def handle_event(self, event):
		etype = event.get('type')
		if etype == 'message':
			if event.get('is_channel') and self.channel_log:
				with open(self.channel_log, 'a', encoding='utf-8') as f:
					f.write('%s\n' % event.get('text', ''))
			text = event.get('text', '')
			for trigger, reply in self.api.triggers.items():
				if trigger in text:
					self.api.send(event.get('chat_id'), reply)
					break
			if self.api.farm is not None:
				self.api.send(
					self.api.farm['chat_id'],
					self.api.farm['reply'])
		if etype == 'message':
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

	# -- plugin loading with hot reload ------------------------------------

	def scan_plugins(self):
		"""Scan the plugins dir: load new .py, reload changed, unload removed."""
		try:
			names = sorted(os.listdir(self.plugins_dir))
		except OSError:
			return
		current = set()
		for name in names:
			if name.endswith('.py'):
				current.add(name)
				self.load_or_reload(name)
		for name in list(self.loaded.keys()):
			if name not in current:
				self.unload_plugin(name)

	def load_plugins(self):
		self.scan_plugins()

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
		try:
			with open(path, 'r', encoding='utf-8') as f:
				source = f.read()
		except OSError:
			return
		record = self.loaded.get(name)
		if record is not None and record['source'] == source:
			return
		if record is not None:
			self.unload_plugin(name)
		before_msg = set(self.api.message_handlers)
		before_item = set(self.api.item_handlers)
		prev_trig_keys = set(self.api.triggers.keys())
		prev_farm = self.api.farm
		namespace = {'vgx': self.api, '__name__': name[:-3]}
		try:
			exec(compile(source, path, 'exec'), namespace)
		except Exception as exc:
			self.write_log('[plugin load error] %s: %s' % (path, exc))
			self.loaded[name] = {
				'source': source,
				'handlers': [],
				'trig_keys': [],
				'farm': None,
			}
			return
		after_msg = set(self.api.message_handlers)
		after_item = set(self.api.item_handlers)
		new_handlers = [h for h in after_msg if h not in before_msg]
		new_handlers += [h for h in after_item if h not in before_item]
		new_trig_keys = [k for k in self.api.triggers if k not in prev_trig_keys]
		farm = self.api.farm if self.api.farm != prev_farm else None
		self.loaded[name] = {
			'source': source,
			'handlers': new_handlers,
			'trig_keys': new_trig_keys,
			'farm': farm,
		}


def main():
	parser = argparse.ArgumentParser()
	parser.add_argument('--events-dir', required=True)
	parser.add_argument('--send-dir', required=True)
	parser.add_argument('--plugins', required=True)
	parser.add_argument('--channel-log')
	parser.add_argument('--log')
	args = parser.parse_args()

	host = Host(args.events_dir, args.send_dir, args.plugins, args.channel_log, args.log)
	while True:
		host.scan_plugins()
		host.scan_events()
		time.sleep(0.2)
