# Плагин API (Python-only, Stage 3)

VgxGram поддерживает плагины на Python через встроенный рантайм Python
(sidecar-процесс `python.exe`). Lua убран — плагины только на Python.
Версия API хоста — `5` (см. `status.json -> "api"`).

Плагины — файлы `.py` в папке плагинов либо пакеты `.vgxplugin`
(zip-архив с `manifest.json`, `plugin.py`, иконкой и ресурсами).

## 1. Манифест

В начале файла плагина задаётся словарь `PLUGIN`:

```python
PLUGIN = {
    "id": "my_plugin",              # необязательно; id пакета
    "name": "Приветствие",          # отображается в настройках
    "version": "1.0",
    "author": "VgxGram",
    "description": "Автоответ на слово «привет»",
    "permissions": ["messages:read", "messages:send"],
    "requires": [],                 # имена файлов/ID плагинов-зависимостей
    "api_version": 5,               # если больше API хоста — плагин не грузится
    "update_url": "",               # ссылка на JSON-манифест обновлений
    "icon": "icon.png",             # ресурс из пакета
    "settings": [],                 # схема настроек (см. ниже)
}
```

Поля `id`, `name`, `version`, `author`, `description`, `update_url`,
`icon`, `sha256`, `permissions`, `requires`, `api_version`, `settings`
читаются из `manifest.json` установленного пакета и перекрывают
одноимённые поля из `PLUGIN` в `plugin.py`.

### Зависимости (`requires`) и `api_version`

- `requires` — список имён файлов (`"eco_demo.py"`), ID или имён плагинов.
  Хост загружает зависимости раньше зависимого плагина (топологический
  порядок). Если зависимости нет на диске, она выключена, упала при
  загрузке или образует цикл — плагин не загружается, в статусе
  показывается ошибка «требует плагин …» / «зависимость … не загружена» /
  «циклическая зависимость: …».
- `api_version` (по умолчанию `1`) — версия API, нужная плагину. Если она
  больше версии API хоста (`5`), плагин не загружается с ошибкой
  «требует API vN (доступно v5)».

### Разрешения (permissions)

Разрешения проверяются хостом на уровне API. Пользователь выдаёт их в
настройках плагина (кнопка «Разрешить все»); до выдачи плагин работает в
ограниченном режиме, а в статусе отображается «требует разрешения».

| Разрешение | Что даёт | Без него |
|---|---|---|
| `messages:read` | текст, отправитель, `entities`, `media_type` и метаданные сообщений в событиях | в событии остаются только `type`, `chat_id`, `item_id`, `message_id`, `is_channel`, `chat_type`, `command`, `name`, `plugin`; поле `text` пустое |
| `messages:send` | `vgx.send`, `vgx.reply`, `vgx.send_file`, `vgx.edit`, `vgx.delete`, `vgx.forward`, `vgx.react`, `vgx.mark_read`, `vgx.triggers`, `vgx.farm` | вызов вызывает `PermissionError` (ошибка изолируется, см. раздел 6) |
| `chats:read` | доступ к списку чатов (зарезервировано) | — |
| `network` | доступ в интернет (зарезервировано) | — |
| `files:plugin` | чтение своих ресурсов через `vgx.asset_path(name)` (и зарезервированные файловые операции) | `asset_path` вызывает `PermissionError` |
| `clipboard` | буфер обмена (зарезервировано) | — |
| `ui` | пункты меню сообщения, диалоги ввода и тосты (`vgx.menu`, `vgx.dialog`, `vgx.toast`) | вызов этих методов вызывает `PermissionError`, пункты меню не появляются |

Старые алиасы: `messages` → `messages:read` + `messages:send`,
`chats` → `chats:read`, `files` → `files:plugin`. Если плагин не указал
`permissions` вовсе, считается, что он просит `messages:read` +
`messages:send` (обратная совместимость). Разрешения хранятся в
`<state-dir>/permissions.json`.

## 2. Глобальное окружение

При выполнении файла плагина в области видимости доступны:

- `vgx` — объект API (см. ниже);
- `storage` — персистентный словарь плагина (`get`/`set`/`update`/`pop`);
  данные сохраняются в `storage/<имя_плагина>.json`.

## 3. События

### `vgx.on(event, handler)` / декоратор

```python
@vgx.on("message")
def on_message(event):
    ...

vgx.on("edit", lambda event: vgx.log(event["message_id"]))
```

Поддерживаемые события (обработчик получает один словарь `event`):

- `message` — новое сообщение (и исходящее тоже). Поля: `type`, `chat_id`,
  `text`, `is_channel`, `item_id`, `message_id`, `chat_type`
  (`private`/`group`/`supergroup`/`channel`), `from_id`, `from_name`,
  `is_outgoing`, `date`, `has_media`, `reply_to` (если ответ),
  `topic_root_id` (если есть), `media_type` (`photo`, `video`,
  `video_message`, `animation`, `sticker`, `voice`, `audio`, `document`,
  `poll`, `location`, `contact`, `webpage`, `game`, `call`, `todo`,
  `media`; только при наличии медиа), `entities` (список
  `{type, offset, length, data?}` — `url`, `text_url`, `email`, `hashtag`,
  `cashtag`, `mention`, `mention_name`, `custom_emoji`, `bot_command`,
  `media_timestamp`, `phone`, `bank_card`, `bold`, `semibold`, `italic`,
  `underline`, `strike`, `code`, `pre`, `blockquote`, `spoiler`,
  `subscript`, `superscript`, `marked`, `date`).
- `item` — событие элемента без текста (медиа, реакции и т.п.); поля те же.
- `edit` — сообщение отредактировано (поля как у `message`, включая
  `media_type` и `entities`); вызывается в том числе для собственных правок
  через `vgx.edit`.
- `delete` — сообщение удалено (поля как у `message`); событие приходит
  до удаления элемента, в том числе при удалении через `vgx.delete`.
- `reaction` — реакция поставлена/снята/обновлена. Поля как у `message`,
  плюс `emoji` (поставленная/снятая эмодзи, может быть пустой при
  обновлении с сервера) и `reactions` — список `{emoji, count, my}`.
- `chat_open` — открыт чат: `type`, `chat_id`, `chat_type`, `name`,
  `is_channel`, `is_user`.
- `chat_close` — закрыт/сменён чат (те же поля).
- `notification` — показано уведомление по сообщению (поля как у
  `message`).
- `typed_command` — исходящее сообщение начинается с `/` (латиница или
  кириллица — как в тексте): поля как у `message`, плюс `command`
  (без `/` и `@username`, в нижнем регистре) и `args` (остаток строки).
- `timer` — сработал таймер (см. `every/after/daily`): `name`, `count`,
  `date`.
- `startup` — плагин загружен (`{type, plugin}`).
- `shutdown` — плагин выгружается/перезагружается или клиент закрывается
  (`{type, plugin}`).
- `settings` — изменена настройка плагина: `{type, key, value, values}`.
- Любое собственное имя (например, `eco:ping`) — события от других
  плагинов через `vgx.emit`.

### `vgx.emit(name, data=None, **kwargs)`

Отправляет собственное событие всем загруженным плагинам (включая
отправителя), у которых есть обработчик `name`. Если `data` — словарь, его
поля добавляются в событие; добавляются `type=name` и `plugin` отправителя.
Аргументы `**kwargs` также добавляются в событие. Вложенность `emit`
ограничена (16 уровней).

```python
vgx.on("startup", lambda e: vgx.emit("eco:ping", {"from": "eco_demo"}))
vgx.on("eco:ping", lambda e: vgx.log(e["from"]))
```

## 4. Таймеры

```python
@vgx.every(60)
def tick(event):
    # event: name, count (с 1), date
    vgx.log("tick %d" % event["count"])

vgx.after(5, lambda event: vgx.toast("Прошло 5 секунд"))
vgx.daily("09:00", lambda event: vgx.log("Доброе утро"))
vgx.schedule(30, handler)        # число = каждые N секунд
vgx.schedule("09:00", handler)   # HH:MM = ежедневно
vgx.schedule("45", handler)      # строка-число = каждые N секунд
```

- `every(seconds, handler=None, name=None)` — повторять каждые
  `seconds` (минимум 0.2 с); можно использовать как декоратор.
- `after(seconds, handler=None, name=None)` — один раз через
  `seconds` (минимум 0.1 с).
- `daily("HH:MM", handler=None, name=None)` — каждый день в локальное
  время.
- `schedule(when, handler=None, name=None)` — универсальная обёртка.
- Таймеры плагина перезапускаются при перезагрузке его файла и удаляются
  при выгрузке.

## 5. Действия с сообщениями

Требуют разрешение `messages:send`. Плагин не отправляет запросы сам —
он пишет JSON-запрос в каталог отправок хоста (`req_*.json` с полем
`action`), а C++-часть VgxGram выполняет его через API Telegram.

- `vgx.send(chat_id, text, reply_to=None)` — отправить текст (опционально
  ответом на `reply_to`).
- `vgx.reply(event, text)` — ответить на событие (`chat_id` и
  `reply_to=event["message_id"]`).
- `vgx.send_file(chat_id, path, caption="", reply_to=None)` — отправить
  локальный файл как документ (с подписью) через встроенный загрузчик
  клиента.
- `vgx.edit(chat_id, message_id, text)` — отредактировать своё сообщение
  (проверяется `allowsEdit`; spoiler-медиа сохраняется).
- `vgx.delete(chat_id, message_id)` — удалить сообщение (revoke).
- `vgx.forward(chat_id, message_id, to_chat_id)` — переслать сообщение в
  другой чат.
- `vgx.react(chat_id, message_id, emoji)` — переключить реакцию (поставить
  или снять).
- `vgx.mark_read(chat_id, message_id)` — отметить чат прочитанным до
  сообщения (`readInboxTill`) и отметить содержимое сообщения прочитанным
  (`markContentsRead`).

```python
vgx.send(chat_id, "Ответ", reply_to=event["message_id"])
vgx.send_file(chat_id, r"C:\temp\report.pdf", caption="Отчёт")
vgx.edit(chat_id, message_id, "Новый текст")
vgx.delete(chat_id, message_id)
vgx.forward(chat_id, message_id, other_chat_id)
vgx.react(chat_id, message_id, "🔥")
vgx.mark_read(chat_id, message_id)
```

## 6. Изоляция ошибок

Ошибки в обработчиках, командах, пунктах меню, таймерах, триггерах и при
загрузке плагина не роняют хост и другие плагины:

- исключение перехватывается (`BaseException`, кроме `KeyboardInterrupt`),
  плагин остаётся загруженным и продолжает получать события;
- в записи плагина (`status.json` и настройки) увеличивается `errors`,
  сохраняется `last_error` (контекст + полный traceback) и
  `last_error_time`;
- запись попадает в лог хоста с префиксом `[plugin error] имя: контекст:
  traceback`.

При ошибке загрузки (синтаксис, исключение при исполнении файла,
`api_version` больше API хоста, не найдена зависимость) плагин не
загружается, в `error` пишется причина, статус в настройках — «ошибка».

## 7. Меню, диалоги, тосты, команды, настройки

### `vgx.command(name, title)` / `vgx.command(name, title, handler)`

Кнопка-команда в настройках плагина. Вызов генерирует событие `action`,
обработчик получает `{type, plugin, name}`:

```python
@vgx.command("hello", "Поздороваться")
def hello(event):
    vgx.send(event["chat_id"], "Привет!")
```

### `vgx.menu(title, handler)` / декоратор (нужно `ui`)

Пункт в подменю «Плагины» контекстного меню сообщения. Обработчик
получает поля сообщения (с учётом `messages:read`):

```python
@vgx.menu("Ответить шаблоном")
def answer(event):
    vgx.send(event["chat_id"],
             vgx.setting("prefix", "Ответ: ") + event["text"])
```

### `vgx.dialog(title, fields, handler)` (нужно `ui`)

Диалог ввода. Поля — список `{key, title, placeholder, default}` (или
строки). После «Сохранить» вызывается `handler(values)` со словарём
`{key: text}`, при отмене — `handler(None)`.

### `vgx.toast(text)` / `vgx.notify(title, text=None)` (нужно `ui`)

Всплывающее уведомление в клиенте.

### Настройки плагина (`PLUGIN["settings"]`)

```python
PLUGIN = {
    "name": "Мой плагин",
    "permissions": ["ui", "messages:read", "messages:send"],
    "settings": [
        {"key": "enabled", "type": "toggle", "title": "Включить", "default": True},
        {"key": "prefix", "type": "text", "title": "Приставка", "default": "Ответ: "},
        {"key": "mode", "type": "select", "title": "Режим",
         "options": [{"value": "append", "title": "Дополнить"}], "default": "append"},
    ],
}
```

Типы полей: `toggle`, `text`, `number`, `color`, `select`. Значения
сохраняются в `<state-dir>/settings/<имя_плагина>.json`.

- `vgx.setting(key, default=None)` — текущее значение настройки;
- `@vgx.on("settings")` — обработчик изменений.

### Триггеры и ферма

- `vgx.triggers = {'привет': 'Привет! Это плагин VgxGram.'}` — автоответ
  на подстроку в тексте сообщения (требует `messages:send`).
- `vgx.farm = {'chat_id': 123, 'reply': '...'}` — автоотправка в чат фермы
  на каждое сообщение (требует `messages:send`).

## 8. Пакеты `.vgxplugin`, ресурсы и обновления

Пакет — zip-файл с расширением `.vgxplugin` (до 5 МБ, до 64 файлов):

```
manifest.json     # обязательно: id (A-Za-z0-9_-), name, version, author,
                  # description, permissions, requires, api_version, update_url, icon
plugin.py         # обязательно: код плагина
assets/...        # ресурсы; доступны как vgx.asset_path("имя") (нужно files:plugin)
icon.png          # иконка (ресурс)
```

Установка:

- кнопка «Установить .vgxplugin…» в настройках плагинов;
- перетаскивание `.vgxplugin` на страницу настроек «Плагины»;
- автоматически при обновлении.

После распаковки `plugin.py` сохраняется как `<plugins>/<id>.py`, описание —
в `<state-dir>/packages/<id>.json` (вместе с `sha256` архива), ресурсы — в
`<plugins>/assets/<id>/`. Пути с `..`, абсолютные пути и слишком большие
файлы отклоняются.

- `vgx.asset_path(name)` — абсолютный путь к ресурсу плагина из пакета
  (`assets/` отбрасывается: `vgx.asset_path("icon.png")`). Требует
  `files:plugin`.

### Автообновление с GitHub

Если в манифесте указан `update_url`, хост (раз в 3 часа, а также по
кнопке «Проверить обновление» в настройках плагина) скачивает JSON:

```json
{
  "version": "1.1",
  "download_url": "https://github.com/user/repo/releases/download/v1.1/plugin.vgxplugin",
  "sha256": "64-символьный hex sha256 файла .vgxplugin"
}
```

- Если `version` в удалённом манифесте новее установленной, плагин
  скачивается (до 5 МБ) и устанавливается; `sha256` архива обязателен и
  проверяется (можно указать и в `manifest.json` самого пакета).
- Несовпадение хеша, неверные ссылки (не http/https) и ошибки сети
  отклоняются с записью в лог и тостом при ручной проверке.

## 9. Консоль (REPL) и лог

- В настройках плагина кнопка «Консоль Python (REPL)» открывает окно, где
  можно выполнять код в пространстве имён плагина (`vgx`, `storage`,
  обработчики). Ввод — expression или блок кода; результат, `stdout` и
  traceback показываются в окне результата.
- Кнопка «Лог плагина» показывает строки `host.log`, относящиеся к этому
  плагину (до 500 последних строк); «Показать лог в окне» — весь лог.
- Каждая отправка и отмена разрешения пишутся в лог с префиксом
  `[audit]` / `[permission]`.

## 10. Жизненный цикл, логи и статус

- Новый `.py` файл загружается автоматически; изменённый — перезагружается
  (старые обработчики, таймеры, команды и меню заменяются); удалённый —
  выгружается. При выгрузке вызывается `shutdown`.
- При запуске клиента хост стартует раньше загрузки плагинов; при
  выключении API/выходе клиент шлёт событие `shutdown`, ждёт ~450 мс и
  завершает процесс хоста.
- `is_channel == true` сообщения дописываются в канал-лог (опция
  `--channel-log`).
- `<state-dir>/status.json` содержит `api`, `updated` и список плагинов:
  `file`, `id`, `name`, `version`, `author`, `description`, `permissions`,
  `granted`, `enabled`, `loaded`, `error`, `commands`, `menus`, `settings`,
  `setting_values`, `requires`, `api_version`, `update_url`, `icon`,
  `sha256`, `timers`, `errors`, `last_error`.
- В настройках плагина показываются статус («работает», «работает
  (ошибок: N)», «ошибка», «требует разрешения», «выключен», «ожидает»),
  зависимости, версия API, число таймеров, последняя ошибка и traceback.

## 11. Примеры

- [`plugins/greeting.py`](../../plugins/greeting.py) — триггер «привет» и
  команда «hello».
- [`plugins/menu_demo.py`](../../plugins/menu_demo.py) — меню сообщения,
  диалог, тост, настройки.
- [`plugins/eco_demo.py`](../../plugins/eco_demo.py) — события `edit`,
  `delete`, `reaction`, `chat_open`, `typed_command`, `startup`/`shutdown`,
  `vgx.emit`, команда `/eco` с действиями `send`, `react`, `edit`,
  `delete`, `after`.
- [`plugins/eco_dep.py`](../../plugins/eco_dep.py) — зависимость
  `requires: ["eco_demo.py"]` и обмен событиями `eco:ping`/`eco:pong`.
