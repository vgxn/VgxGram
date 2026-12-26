# VgxGram: пример плагина (Этап 2).
# Демонстрирует настройки плагина, пункты меню сообщения, диалог ввода и тост.

PLUGIN = {
    "name": "Демо меню и настроек",
    "version": "1.0",
    "author": "VgxGram",
    "description": "Пример плагина: пункты в меню сообщения, диалог ввода, тост и настройки плагина.",
    "permissions": ["ui", "messages:read", "messages:send"],
    "settings": [
        {
            "key": "enabled",
            "type": "toggle",
            "title": "Включить демо",
            "description": "Показывать пункты меню плагина",
            "default": True,
        },
        {
            "key": "prefix",
            "type": "text",
            "title": "Приставка к ответу",
            "placeholder": "Ответ: ",
            "default": "Ответ: ",
        },
        {
            "key": "mode",
            "type": "select",
            "title": "Режим работы",
            "options": [
                {"value": "append", "title": "Дополнить текст сообщения"},
                {"value": "dialog", "title": "Спрашивать текст в диалоге"},
            ],
            "default": "append",
        },
    ],
}


@vgx.on("settings")
def on_settings(event):
    vgx.log("настройка %s = %s" % (event["key"], event["value"]))


@vgx.menu("Ответить через плагин")
def answer(event):
    if not vgx.setting("enabled", True):
        vgx.toast("Демо выключено в настройках плагина")
        return
    chat_id = event.get("chat_id")
    if chat_id is None:
        return
    if vgx.setting("mode", "append") == "dialog":
        ask_dialog(event)
        return
    prefix = vgx.setting("prefix", "Ответ: ") or "Ответ: "
    vgx.send(chat_id, prefix + event.get("text", ""))


@vgx.menu("Отправить сообщение через диалог")
def ask_dialog(event):
    chat_id = event.get("chat_id")
    if chat_id is None:
        return

    def done(values):
        if not values or not values.get("text"):
            return
        vgx.send(chat_id, values["text"])
        vgx.toast("Сообщение отправлено")

    vgx.dialog(
        "Сообщение в чат",
        [
            {"key": "text", "title": "Текст", "placeholder": "Введите текст"},
        ],
        done,
    )
