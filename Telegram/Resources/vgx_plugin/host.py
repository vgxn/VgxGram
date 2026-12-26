# VgxGram plugin host.
# Runs as a sidecar process: python.exe -c <bootstrap> --events-dir ... --send-dir ...
# C++ writes event JSON files into --events-dir; this host processes them
# (channel log, triggers, farm) and may write send-request files into --send-dir.

import argparse
import json
import os
import sys
import time


class PluginAPI:
	"""Shared API exposed to plugins as the global `vgx`."""

	def __init__(self, host):
		self.host = host
		self.message_handlers = []
		self.item_handlers = []
		self.triggers = {}
		self.farm = None

	def on(self, event, handler=None):
		if callable(event):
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
			for handler in self.api.message_handlers:
				try:
					handler(event)
				except Exception as exc:
					self.write_log('[plugin handler error] %s' % exc)
		if etype == 'item':
			for handler in self.api.item_handlers:
				try:
					handler(event)
				except Exception as exc:
					self.write_log('[plugin handler error] %s' % exc)

	def load_plugins(self):
		try:
			names = sorted(os.listdir(self.plugins_dir))
		except OSError:
			return
		for name in names:
			path = os.path.join(self.plugins_dir, name)
			if name.endswith('.py'):
				self.load_python_plugin(path)
			elif name.endswith('.lua'):
				self.load_lua_plugin(path)

	def load_python_plugin(self, path):
		with open(path, 'r', encoding='utf-8') as f:
			source = f.read()
		namespace = {'vgx': self.api, '__name__': os.path.basename(path)[:-3]}
		try:
			exec(compile(source, path, 'exec'), namespace)
		except Exception as exc:
			self.write_log('[plugin load error] %s: %s' % (path, exc))

	def load_lua_plugin(self, path):
		try:
			import lupa
		except ImportError:
			self.write_log('[plugin load error] lupa is not available')
			return
		lua = lupa.LuaRuntime(unpack_returned_tuples=True)
		api = lua.table()
		api.on = self.api.on
		api.send = lambda chat_id, text: self.api.send(chat_id, text)
		api.log = lambda text: self.api.log(text)
		lua.globals()['vgx'] = api
		try:
			with open(path, 'r', encoding='utf-8') as f:
				source = f.read()
			lua.execute(source)
		except Exception as exc:
			self.write_log('[lua plugin load error] %s: %s' % (path, exc))


def main():
	parser = argparse.ArgumentParser()
	parser.add_argument('--events-dir', required=True)
	parser.add_argument('--send-dir', required=True)
	parser.add_argument('--plugins', required=True)
	parser.add_argument('--channel-log')
	parser.add_argument('--log')
	args = parser.parse_args()

	host = Host(args.events_dir, args.send_dir, args.plugins, args.channel_log, args.log)
	host.load_plugins()
	while True:
		host.scan_events()
		time.sleep(0.2)
