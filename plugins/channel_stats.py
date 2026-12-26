# VgxGram: пример плагина.
# Считает сообщения каналов по чатам и пишет статистику в лог.

PLUGIN = {
    "name": "Статистика каналов",
    "version": "1.0",
    "author": "VgxGram",
    "description": "Считает количество сообщений в каналах по каждому чату. Команда выводит сводку в лог плагинов.",
    "permissions": ["messages:read"],
}

stats = storage.get("stats", {})


@vgx.on("message")
def on_message(event):
    if not event.get("is_channel"):
        return
    chat_id = str(event.get("chat_id"))
    stats[chat_id] = stats.get(chat_id, 0) + 1
    storage["stats"] = stats


@vgx.command("summary", "Вывести сводку в лог")
def summary(event):
    if not stats:
        vgx.log("каналы ещё не попадались")
        return
    parts = ["%s: %d" % (chat, count) for chat, count in sorted(stats.items())]
    vgx.log("сводка по каналам — " + ", ".join(parts))
