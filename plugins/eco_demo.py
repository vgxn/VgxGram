# VgxGram: пример плагина (Этап 3).
# Демонстрирует новые события (edit/delete/reaction/chat_open/typed_command),
# таймеры, обмен событиями между плагинами и действия (edit/react/delete/send).

PLUGIN = {
    "name": "Демо событий и таймеров",
    "version": "1.0",
    "author": "VgxGram",
    "description": "Считает правки, удаления и реакции, отвечает на команду /eco и шлёт событие eco:ping другим плагинам.",
    "permissions": ["messages:read", "messages:send", "ui"],
    "requires": [],
    "api_version": 5,
    "settings": [
        {
            "key": "counter",
            "type": "toggle",
            "title": "Считать события",
            "description": "Сохранять счётчики правок, удалений и реакций в storage",
            "default": True,
        },
    ],
}


def bump(key):
    if vgx.setting("counter", True):
        storage[key] = int(storage.get(key, 0)) + 1


@vgx.on("startup")
def on_startup(event):
    vgx.log("eco_demo запущен, api v%d" % 5)
    vgx.emit("eco:ping", {"from": "eco_demo"})


@vgx.on("shutdown")
def on_shutdown(event):
    vgx.log("eco_demo выключен")


@vgx.on("edit")
def on_edit(event):
    bump("edits")


@vgx.on("delete")
def on_delete(event):
    bump("deletes")


@vgx.on("reaction")
def on_reaction(event):
    bump("reactions")


@vgx.on("chat_open")
def on_chat_open(event):
    storage["last_opened_chat"] = event.get("chat_id")


@vgx.on("eco:pong")
def on_pong(event):
    vgx.log("получен eco:pong от %s" % event.get("from"))


@vgx.on("typed_command")
def on_command(event):
    if event.get("command") != "eco":
        return
    args = (event.get("args") or "").strip()
    chat_id = event.get("chat_id")
    message_id = event.get("message_id")
    if chat_id is None:
        return
    if args == "stats":
        vgx.send(
            chat_id,
            "правки=%s удаления=%s реакции=%s"
            % (
                storage.get("edits", 0),
                storage.get("deletes", 0),
                storage.get("reactions", 0),
            ),
            reply_to=message_id,
        )
    elif args.startswith("react ") and message_id is not None:
        vgx.react(chat_id, message_id, args.split(None, 1)[1])
    elif args.startswith("edit ") and message_id is not None:
        vgx.edit(chat_id, message_id, args.split(None, 1)[1])
    elif args == "delete" and message_id is not None:
        vgx.delete(chat_id, message_id)
    elif args.startswith("after "):
        text = args.split(None, 1)[1]
        vgx.after(2, lambda ev: vgx.send(chat_id, "Отложено: " + text))
    else:
        vgx.send(
            chat_id,
            "/eco stats | /eco react 🔥 | /eco edit новый текст | /eco delete | /eco after текст",
            reply_to=message_id,
        )
