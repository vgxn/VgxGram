# VgxGram: пример зависимого плагина (Этап 3).
# Требует плагин eco_demo.py и слушает его событие eco:ping.

PLUGIN = {
    "name": "Демо зависимостей",
    "version": "1.0",
    "author": "VgxGram",
    "description": "Пример requires: загружается после eco_demo.py и отвечает на его событие eco:ping.",
    "permissions": ["messages:read"],
    "requires": ["eco_demo.py"],
    "api_version": 5,
}


@vgx.on("eco:ping")
def on_ping(event):
    vgx.log("получен eco:ping от %s" % event.get("from"))
    vgx.emit("eco:pong", {"from": "eco_dep"})
