# Пример плагина VgxGram (Python).
# Плагин умеет автоответить на триггер «привет»
# и логировать входящие сообщения.

vgx.triggers = {'привет': 'Привет! Это плагин VgxGram.'}


def on_message(event):
    vgx.log('message: %s' % event.get('text', ''))


vgx.on('message', on_message)
