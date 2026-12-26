# VgxGram: пример плагина.
# Автоответ на триггер и кнопка-команда в настройках плагинов.

PLUGIN = {
    "name": "Приветствие",
    "version": "1.1",
    "author": "VgxGram",
    "description": "Автоответ на слово «привет» и кнопка-команда для тестового сообщения.",
    "permissions": ["messages:read", "messages:send"],
}

TRIGGER = "привет"
REPLY = "Привет! Это плагин VgxGram."

vgx.triggers = {TRIGGER: REPLY}


@vgx.on("message")
def on_message(event):
    chat_id = event.get("chat_id")
    if chat_id is not None:
        storage["last_chat"] = chat_id
    vgx.log("message in chat %s" % chat_id)


@vgx.command("hello", "Поздороваться в последнем чате")
def hello(event):
    chat_id = storage.get("last_chat")
    if chat_id is None:
        vgx.log("command 'hello': нет чата, где плагин уже видел сообщения")
        return
    vgx.send(chat_id, REPLY)
