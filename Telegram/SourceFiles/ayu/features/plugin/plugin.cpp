// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/features/plugin/plugin.h"

#include "api/api_common.h"
#include "api/api_editing.h"
#include "apiwrap.h"
#include "base/debug_log.h"
#include "base/unixtime.h"
#include "boxes/abstract_box.h"
#include "core/file_utilities.h"
#include "data/data_document.h"
#include "data/data_drafts.h"
#include "data/data_histories.h"
#include "data/data_media_types.h"
#include "data/data_message_reaction_id.h"
#include "data/data_msg_id.h"
#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "history/history.h"
#include "main/main_session.h"
#include "ayu/ayu_settings.h"
#include "ayu/libs/json.hpp"
#include "core/application.h"
#include "core/version.h"
#include "history/history_item.h"
#include "storage/localimageloader.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_entity.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QProcess>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QUrl>

namespace AyuFeatures::Plugin {
namespace {

constexpr auto kCatalogUrl
	= "https://raw.githubusercontent.com/vgxn/VgxGram/main/plugins/catalog.json";
constexpr auto kMaxCatalogSize = 512 * 1024;
constexpr auto kMaxPluginSize = 1024 * 1024;
constexpr auto kNetworkTimeoutMs = 20000;
constexpr auto kMaxRedirects = 5;

[[nodiscard]] QString FeatureRoot() {
	return cWorkingDir() + QLatin1Char('/') + QLatin1String("vgx_plugin");
}

[[nodiscard]] QString EventsDir() {
	return FeatureRoot() + QLatin1Char('/') + QLatin1String("events");
}

[[nodiscard]] QString SendDir() {
	return FeatureRoot() + QLatin1Char('/') + QLatin1String("send");
}

[[nodiscard]] QString ChannelLogPath() {
	return FeatureRoot() + QLatin1Char('/') + QLatin1String("channel.log");
}

[[nodiscard]] QString PluginsDir() {
	const auto dir = AyuSettings::getInstance().pluginDir();
	if (!dir.isEmpty()) {
		return dir;
	}
	return cWorkingDir() + QLatin1Char('/') + QLatin1String("plugins");
}

[[nodiscard]] QString RuntimeRoot() {
	return cWorkingDir() + QLatin1Char('/') + QLatin1String("proxy_runtime");
}

[[nodiscard]] QString RuntimePluginsDir() {
	return RuntimeRoot() + QLatin1Char('/') + QLatin1String("plugins");
}

[[nodiscard]] QString DisabledPath() {
	return FeatureRoot() + QLatin1Char('/') + QLatin1String("disabled.json");
}

[[nodiscard]] QString CatalogPath() {
	return FeatureRoot() + QLatin1Char('/') + QLatin1String("catalog.json");
}

[[nodiscard]] QString BundledCatalogPath() {
	return RuntimePluginsDir() + QLatin1Char('/') + QLatin1String("catalog.json");
}

[[nodiscard]] bool IsSafePluginFile(const QString &name) {
	if (!name.endsWith(QStringLiteral(".py")) || name.size() <= 3) {
		return false;
	}
	return !name.contains('/')
		&& !name.contains('\\')
		&& !name.contains("..")
		&& !name.startsWith(".");
}

[[nodiscard]] QNetworkRequest MakeRequest(const QUrl &url) {
	QNetworkRequest request(url);
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::NoLessSafeRedirectPolicy);
	request.setMaximumRedirectsAllowed(kMaxRedirects);
	request.setAttribute(
		QNetworkRequest::CacheLoadControlAttribute,
		QNetworkRequest::AlwaysNetwork);
	request.setRawHeader("Cache-Control", "no-cache");
	request.setHeader(
		QNetworkRequest::UserAgentHeader,
		u"VgxGram/"_q + QString::fromLatin1(AppVersionStr));
	request.setTransferTimeout(kNetworkTimeoutMs);
	return request;
}

[[nodiscard]] QNetworkAccessManager *Network() {
	static auto manager = new QNetworkAccessManager();
	return manager;
}

bool WriteFileAtomic(const QString &path, const QByteArray &data) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	const auto tmp = path + QLatin1String(".tmp");
	auto file = QFile(tmp);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return false;
	}
	const auto written = file.write(data);
	file.close();
	if (written != data.size()) {
		QFile::remove(tmp);
		return false;
	}
	QFile::remove(path);
	return QFile::rename(tmp, path);
}

[[nodiscard]] QStringList ReadDisabled() {
	auto result = QStringList();
	auto file = QFile(DisabledPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return result;
	}
	const auto parsed = QJsonDocument::fromJson(file.readAll());
	file.close();
	for (const auto &value : parsed.array()) {
		const auto name = value.toString();
		if (!name.isEmpty()) {
			result.push_back(name);
		}
	}
	return result;
}

bool WriteDisabled(const QStringList &list) {
	auto array = QJsonArray();
	for (const auto &name : list) {
		array.append(name);
	}
	return WriteFileAtomic(
		DisabledPath(),
		QJsonDocument(array).toJson(QJsonDocument::Compact));
}

[[nodiscard]] QString PermissionsPath() {
	return FeatureRoot() + QLatin1Char('/') + QLatin1String("permissions.json");
}

[[nodiscard]] const QStringList &KnownPermissionIds() {
	static const auto kList = QStringList{
		u"messages:read"_q,
		u"messages:send"_q,
		u"chats:read"_q,
		u"network"_q,
		u"files:plugin"_q,
		u"clipboard"_q,
		u"ui"_q,
	};
	return kList;
}

[[nodiscard]] QJsonObject ReadPermissionsObject() {
	auto file = QFile(PermissionsPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}
	const auto parsed = QJsonDocument::fromJson(file.readAll());
	file.close();
	return parsed.isObject() ? parsed.object() : QJsonObject();
}

bool WritePermissionsObject(const QJsonObject &object) {
	return WriteFileAtomic(
		PermissionsPath(),
		QJsonDocument(object).toJson(QJsonDocument::Compact));
}

[[nodiscard]] QStringList JsonToStringList(const QJsonValue &value) {
	auto result = QStringList();
	for (const auto &item : value.toArray()) {
		const auto string = item.toString();
		if (!string.isEmpty()) {
			result.push_back(string);
		}
	}
	return result;
}

[[nodiscard]] QString JsonToSettingString(const QJsonValue &value) {
	if (value.isBool()) {
		return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
	} else if (value.isString()) {
		return value.toString();
	} else if (value.isDouble()) {
		return QString::number(value.toDouble(), 'g', 15);
	}
	return QString();
}

void EnsurePluginsDir() {
	const auto dir = PluginsDir();
	if (QFileInfo::exists(dir)) {
		return;
	}
	QDir().mkpath(dir);
	const auto bundled = RuntimePluginsDir();
	const auto names = QDir(bundled).entryList(
		QStringList{ QStringLiteral("*.py") },
		QDir::Files);
	for (const auto &name : names) {
		if (IsSafePluginFile(name)) {
			QFile::copy(
				bundled + QLatin1Char('/') + name,
				dir + QLatin1Char('/') + name);
		}
	}
}

struct State {
	QProcess *process = nullptr;
	QTimer *poll = nullptr;
	std::atomic<int> eventCounter{0};
	rpl::variable<QString> status = QStringLiteral("Плагины выключены");
};

[[nodiscard]] State &S() {
	static auto *state = new State();
	return *state;
}

void SetStatus(const QString &value) {
	S().status = value;
}

void EnsureDirs() {
	QDir().mkpath(EventsDir());
	QDir().mkpath(SendDir());
}

void WriteEvent(const QString &json) {
	EnsureDirs();
	auto &state = S();
	const auto name = QStringLiteral("evt_")
		+ QString::number(state.eventCounter.fetch_add(1))
		+ QLatin1Char('_')
		+ QString::number(QCoreApplication::applicationPid())
		+ QStringLiteral(".json");
	const auto path = EventsDir() + QLatin1Char('/') + name;
	const auto temp = path + QStringLiteral(".tmp");
	auto file = QFile(temp);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		LOG(("Plugin: cannot write event file %1").arg(path));
		return;
	}
	const auto data = json.toUtf8();
	if (file.write(data) != data.size()) {
		LOG(("Plugin: short write for %1").arg(path));
	}
	file.close();
	if (QFile::exists(path)) {
		QFile::remove(path);
	}
	if (!QFile::rename(temp, path)) {
		QFile::remove(temp);
		LOG(("Plugin: cannot publish event file %1").arg(path));
	}
}

void KillProcess() {
	auto &state = S();
	if (state.process) {
		if (state.process->state() != QProcess::NotRunning) {
			state.process->kill();
			if (!state.process->waitForFinished(1000)) {
				state.process->kill();
				state.process->waitForFinished(500);
			}
		}
		state.process->deleteLater();
		state.process = nullptr;
	}
	if (state.poll) {
		state.poll->stop();
		state.poll->deleteLater();
		state.poll = nullptr;
	}
}

void Stop() {
	auto &state = S();
	if (state.process && state.process->state() != QProcess::NotRunning) {
		// Give plugins a chance to process the 'shutdown' event.
		nlohmann::json j;
		j["type"] = "shutdown";
		WriteEvent(QString::fromStdString(j.dump()));
		QThread::msleep(450);
	}
	KillProcess();
	SetStatus(QStringLiteral("Плагины выключены"));
}

void ShowToast(const QString &text) {
	if (text.isEmpty()) {
		return;
	}
	if (const auto window = Core::App().activeWindow()) {
		window->showToast(text);
	}
}

struct DialogField {
	QString key;
	QString title;
	QString placeholder;
	QString defaultValue;
};

void WriteDialogResponse(
		const QString &plugin,
		uint64 id,
		bool canceled,
		const std::vector<std::pair<QString, QString>> &values) {
	EnsureDirs();
	nlohmann::json j;
	j["plugin"] = plugin.toStdString();
	j["id"] = id;
	j["canceled"] = canceled;
	auto vals = nlohmann::json::object();
	for (const auto &[key, value] : values) {
		vals[key.toStdString()] = value.toStdString();
	}
	j["values"] = vals;
	const auto path = SendDir()
		+ QLatin1Char('/')
		+ QStringLiteral("resp_%1_%2.json")
			.arg(QCoreApplication::applicationPid())
			.arg(id);
	WriteFileAtomic(path, QString::fromStdString(j.dump()).toUtf8());
}

void ShowPluginDialog(
		const QString &plugin,
		uint64 id,
		const QString &title,
		const std::vector<DialogField> &fields) {
	auto box = Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(title));
		const auto inputs
			= std::make_shared<std::vector<std::pair<QString, Ui::InputField*>>>();
		for (const auto &field : fields) {
			const auto placeholder = field.placeholder.isEmpty()
				? field.title
				: field.placeholder;
			auto input = box->addRow(
				object_ptr<Ui::InputField>(
					box->verticalLayout(),
					st::defaultInputField,
					rpl::single(placeholder),
					field.defaultValue));
			inputs->push_back({ field.key, input });
		}
		box->addButton(rpl::single(QStringLiteral("Сохранить")), [=] {
			auto values = std::vector<std::pair<QString, QString>>();
			for (const auto &[key, input] : *inputs) {
				values.push_back({ key, input->getLastText() });
			}
			WriteDialogResponse(plugin, id, false, values);
			box->closeBox();
		});
		box->addButton(rpl::single(QStringLiteral("Отмена")), [=] {
			WriteDialogResponse(plugin, id, true, {});
			box->closeBox();
		});
		box->setFocusCallback([=] {
			if (!inputs->empty()) {
				inputs->front().second->setFocusFast();
			}
		});
	});
	Ui::show(std::move(box));
}

void ShowPluginText(const QString &title, const QString &text) {
	auto box = Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(title.isEmpty()
			? QStringLiteral("Плагин")
			: title));
		box->setWidth(st::boxWidth);
		const auto label = box->addRow(
			object_ptr<Ui::FlatLabel>(box, text, st::boxLabel),
			st::boxRowPadding);
		label->setSelectable(true);
		box->addButton(rpl::single(QStringLiteral("Закрыть")), [=] {
			box->closeBox();
		});
	});
	Ui::show(std::move(box));
}

void HandleUiRequest(const QByteArray &data) {
	try {
		const auto j = nlohmann::json::parse(
			QString::fromUtf8(data).trimmed().toStdString());
		const auto kind = QString::fromStdString(j.value("type", std::string()));
		if (kind == u"toast"_q) {
			ShowToast(QString::fromStdString(j.value("text", std::string())));
		} else if (kind == u"result"_q) {
			ShowPluginText(
				QString::fromStdString(j.value("title", std::string())),
				QString::fromStdString(j.value("text", std::string())));
		} else if (kind == u"dialog"_q) {
			const auto plugin = QString::fromStdString(
				j.value("plugin", std::string()));
			const auto id = j.value("id", static_cast<uint64>(0));
			const auto title = QString::fromStdString(
				j.value("title", std::string()));
			auto fields = std::vector<DialogField>();
			if (j.contains("fields") && j["fields"].is_array()) {
				for (const auto &raw : j["fields"]) {
					auto field = DialogField();
					field.key = QString::fromStdString(
						raw.value("key", std::string()));
					field.title = QString::fromStdString(
						raw.value("title", std::string()));
					field.placeholder = QString::fromStdString(
						raw.value("placeholder", std::string()));
					field.defaultValue = QString::fromStdString(
						raw.value("default", std::string()));
					if (!field.key.isEmpty()) {
						fields.push_back(std::move(field));
					}
				}
			}
			ShowPluginDialog(plugin, id, title, fields);
		}
	} catch (...) {
	}
}

[[nodiscard]] Main::Session *ActiveSession() {
	if (const auto window = Core::App().activeWindow()) {
		return window->maybeSession();
	}
	return nullptr;
}

[[nodiscard]] HistoryItem *FindPluginItem(
		Main::Session *session,
		uint64 chatId,
		uint64 messageId) {
	if (!session) {
		return nullptr;
	}
	return session->data().message(
		PeerId(PeerIdHelper(chatId)),
		MsgId(messageId));
}

[[nodiscard]] FullReplyTo BuildPluginReply(
		not_null<HistoryItem*> item) {
	auto result = FullReplyTo();
	result.messageId = item->fullId();
	result.topicRootId = item->topicRootId();
	return result;
}

void SendRequest(uint64 chatId, const QString &text, uint64 replyToId = 0) {
	if (const auto window = Core::App().activeWindow()) {
		if (const auto session = window->maybeSession()) {
			const auto history = session->data().history(
				PeerId(PeerIdHelper(chatId)));
			auto action = Api::SendAction(history);
			if (replyToId) {
				if (const auto reply = FindPluginItem(
						session,
						chatId,
						replyToId)) {
					action.replyTo = BuildPluginReply(reply);
				}
			}
			auto message = Api::MessageToSend(std::move(action));
			message.textWithTags = { text, TextWithTags::Tags() };
			session->api().sendMessage(std::move(message));
		}
	}
}

void PollSendRequests() {
	const auto dir = SendDir();
	const auto list = QDir(dir).entryList(QDir::Files);
	for (const auto &name : list) {
		if (!name.endsWith(QStringLiteral(".json"))) {
			continue;
		}
		const auto isSend = name.startsWith(QStringLiteral("req_"));
		const auto isUi = name.startsWith(QStringLiteral("ui_"));
		if (!isSend && !isUi) {
			continue;
		}
		const auto path = dir + QLatin1Char('/') + name;
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			continue;
		}
		const auto data = file.readAll();
		file.close();
		if (isUi) {
			HandleUiRequest(data);
			QFile::remove(path);
			continue;
		}
		try {
			const auto jsonText = QString::fromUtf8(data).trimmed().toStdString();
			const auto j = nlohmann::json::parse(jsonText);
			const auto action = QString::fromStdString(
				j.value("action", std::string("send")));
			const auto chatId = j.value("chat_id", static_cast<uint64>(0));
			if (action == u"send"_q) {
				const auto text = QString::fromStdString(
					j.value("text", std::string()));
				const auto replyId = j.value(
					"reply_to",
					static_cast<uint64>(0));
				SendRequest(chatId, text, replyId);
			} else if (action == u"send_file"_q) {
				const auto session = ActiveSession();
				const auto filePath = QString::fromStdString(
					j.value("path", std::string()));
				const auto caption = QString::fromStdString(
					j.value("caption", std::string()));
				const auto replyId = j.value("reply_to", static_cast<uint64>(0));
				if (!session || !QFileInfo(filePath).isFile()) {
					LOG(("Plugin: cannot send file %1").arg(filePath));
				} else {
					const auto peerId = PeerId(PeerIdHelper(chatId));
					const auto history = session->data().history(peerId);
					auto send = Api::SendAction(history);
					if (replyId) {
						if (const auto reply = FindPluginItem(
								session, chatId, replyId)) {
							send.replyTo = BuildPluginReply(reply);
						}
					}
					auto prepared = Ui::PreparedList();
					prepared.files.emplace_back(filePath);
					prepared.files.back().caption = TextWithTags{
						caption,
						TextWithTags::Tags(),
					};
					session->api().sendFiles(
						std::move(prepared),
						SendMediaType::File,
						nullptr,
						std::move(send));
				}
			} else if (action == u"edit"_q) {
				const auto session = ActiveSession();
				const auto messageId = j.value(
					"message_id",
					static_cast<uint64>(0));
				const auto text = QString::fromStdString(
					j.value("text", std::string()));
				const auto item = FindPluginItem(session, chatId, messageId);
				if (!session || !item) {
					LOG(("Plugin: edit target not found"));
				} else if (!item->allowsEdit(base::unixtime::now())) {
					LOG(("Plugin: message can not be edited"));
				} else {
					const auto spoiler = item->media()
						&& item->media()->hasSpoiler();
					Api::EditTextMessage(
						item,
						TextWithEntities{ text },
						Data::WebPageDraft(),
						Api::SendOptions(),
						[](mtpRequestId) {},
						[](const QString &error, mtpRequestId) {
							LOG(("Plugin: edit error: %1").arg(error));
						},
						spoiler);
				}
			} else if (action == u"delete"_q) {
				const auto session = ActiveSession();
				const auto messageId = j.value(
					"message_id",
					static_cast<uint64>(0));
				const auto item = FindPluginItem(session, chatId, messageId);
				if (!session || !item) {
					LOG(("Plugin: delete target not found"));
				} else {
					const auto itemId = item->fullId();
					item->history()->owner().histories().deleteMessages(
						MessageIdsList{ itemId },
						true);
				}
			} else if (action == u"forward"_q) {
				const auto session = ActiveSession();
				const auto messageId = j.value(
					"message_id",
					static_cast<uint64>(0));
				const auto toChatId = j.value(
					"to_chat_id",
					static_cast<uint64>(0));
				const auto item = FindPluginItem(session, chatId, messageId);
				if (!session || !item || !toChatId) {
					LOG(("Plugin: forward target not found"));
				} else {
					const auto history = session->data().history(
						PeerId(PeerIdHelper(toChatId)));
					auto action = Api::SendAction(history);
					action.clearDraft = false;
					auto draft = Data::ResolvedForwardDraft{
						.items = { item },
						.options = Data::ForwardOptions::PreserveInfo,
					};
					session->api().forwardMessages(
						std::move(draft),
						std::move(action));
				}
			} else if (action == u"react"_q) {
				const auto session = ActiveSession();
				const auto messageId = j.value(
					"message_id",
					static_cast<uint64>(0));
				const auto emoji = QString::fromStdString(
					j.value("emoji", std::string()));
				const auto item = FindPluginItem(session, chatId, messageId);
				if (!session || !item || emoji.isEmpty()) {
					LOG(("Plugin: react target not found"));
				} else if (!item->canReact()
					&& item->chosenReactions().empty()) {
					LOG(("Plugin: message can not be reacted"));
				} else {
					item->toggleReaction(
						Data::ReactionId{ emoji },
						HistoryReactionSource::Selector);
				}
			} else if (action == u"mark_read"_q) {
				const auto session = ActiveSession();
				const auto messageId = j.value(
					"message_id",
					static_cast<uint64>(0));
				const auto item = FindPluginItem(session, chatId, messageId);
				if (!session || !item) {
					LOG(("Plugin: read target not found"));
				} else {
					session->data().histories().readInboxTill(item);
				}
			} else {
				LOG(("Plugin: unknown action %1").arg(action));
			}
			QFile::remove(path);
		} catch (...) {
			QFile::remove(path);
		}
	}
}

void Start() {
	auto &state = S();
	if (!AyuSettings::getInstance().pluginApiEnabled()) {
		Stop();
		return;
	}
	const auto python = RuntimeRoot() + QLatin1String("/python/python.exe");
	if (!QFileInfo::exists(python)) {
		SetStatus(QStringLiteral("Ошибка: встроенный рантайм не найден"));
		return;
	}
	EnsureDirs();
	EnsurePluginsDir();
	KillProcess();
	auto process = new QProcess();
	state.process = process;
	process->setProgram(python);
	const auto bootstrap = QStringLiteral(
		"import sys; sys.path.insert(0, r'%1'); import vgx_plugin; vgx_plugin.main()")
		.arg(RuntimeRoot());
	process->setArguments({
		"-c", bootstrap,
		"--events-dir", EventsDir(),
		"--send-dir", SendDir(),
		"--plugins", PluginsDir(),
		"--channel-log", ChannelLogPath(),
		"--log", HostLogPath(),
		"--state-dir", FeatureRoot(),
	});
	process->setStandardOutputFile(HostLogPath());
	process->setStandardErrorFile(HostLogPath());
	QObject::connect(
		process,
		QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
		[](int exitCode, QProcess::ExitStatus) {
			SetStatus(QStringLiteral("Хост плагинов остановлен (код %1)")
				.arg(exitCode));
		});
	process->start();
	if (!process->waitForStarted(8000)) {
		SetStatus(QStringLiteral("Ошибка: не удалось запустить хост плагинов"));
		KillProcess();
		return;
	}
	auto poll = new QTimer();
	state.poll = poll;
	QObject::connect(
		poll,
		&QTimer::timeout,
		[] {
			PollSendRequests();
		});
	poll->start(250);
	SetStatus(QStringLiteral("Плагины запущены"));
}

[[nodiscard]] bool ParseCatalog(
		const QByteArray &data,
		std::vector<CatalogEntry> *result) {
	auto error = QJsonParseError();
	const auto parsed = QJsonDocument::fromJson(data, &error);
	if (parsed.isNull() || error.error != QJsonParseError::NoError) {
		return false;
	}
	const auto root = parsed.object();
	const auto list = root.value(u"plugins"_q);
	if (!list.isArray()) {
		return false;
	}
	result->clear();
	const auto pluginsDir = PluginsPath();
	for (const auto &value : list.toArray()) {
		const auto object = value.toObject();
		const auto file = QFileInfo(
			object.value(u"file"_q).toString()).fileName();
		if (!IsSafePluginFile(file)) {
			continue;
		}
		auto entry = CatalogEntry();
		entry.id = object.value(u"id"_q).toString();
		entry.name = object.value(u"name"_q).toString();
		entry.version = object.value(u"version"_q).toString();
		entry.author = object.value(u"author"_q).toString();
		entry.description = object.value(u"description"_q).toString();
		entry.file = file;
		entry.url = object.value(u"url"_q).toString();
		entry.bundled = object.value(u"bundled"_q).toBool(false)
			|| QFileInfo::exists(RuntimePluginsDir() + QLatin1Char('/') + file);
		entry.installed = QFileInfo::exists(
			pluginsDir + QLatin1Char('/') + file);
		if (entry.name.isEmpty()) {
			entry.name = file.chopped(3);
		}
		result->push_back(std::move(entry));
	}
	return true;
}

[[nodiscard]] bool ReadCatalogFile(
		const QString &path,
		std::vector<CatalogEntry> *result) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return false;
	}
	const auto data = file.readAll();
	file.close();
	return ParseCatalog(data, result);
}

} // namespace

bool Running() {
	const auto &state = S();
	return state.process && state.process->state() == QProcess::Running;
}

QString PluginsPath() {
	return PluginsDir();
}

QString StatusPath() {
	return FeatureRoot() + QLatin1Char('/') + QLatin1String("status.json");
}

QString HostLogPath() {
	return FeatureRoot() + QLatin1Char('/') + QLatin1String("host.log");
}

std::vector<PluginInfo> Installed() {
	auto result = std::vector<PluginInfo>();
	const auto grantedObject = ReadPermissionsObject();
	const auto pluginsDir = QDir(PluginsDir());
	const auto onDisk = pluginsDir.entryList(
		QStringList{ QStringLiteral("*.py") },
		QDir::Files);
	const auto exists = [&](const QString &file) {
		return onDisk.contains(file);
	};
	auto seen = QSet<QString>();
	auto file = QFile(StatusPath());
	if (file.open(QIODevice::ReadOnly)) {
		const auto parsed = QJsonDocument::fromJson(file.readAll());
		file.close();
		const auto list = parsed.object().value(u"plugins"_q);
		if (list.isArray()) {
			for (const auto &value : list.toArray()) {
				const auto object = value.toObject();
				const auto name = object.value(u"file"_q).toString();
				if (!IsSafePluginFile(name) || !exists(name)) {
					continue;
				}
				auto info = PluginInfo();
				info.file = name;
				info.id = object.value(u"id"_q).toString();
				if (info.id.isEmpty()) {
					info.id = name.chopped(3);
				}
				info.name = object.value(u"name"_q).toString();
				if (info.name.isEmpty()) {
					info.name = name.chopped(3);
				}
				info.version = object.value(u"version"_q).toString();
				info.author = object.value(u"author"_q).toString();
				info.description = object.value(u"description"_q).toString();
				info.error = object.value(u"error"_q).toString();
				info.enabled = object.value(u"enabled"_q).toBool(true);
				info.loaded = object.value(u"loaded"_q).toBool(false);
				info.updateUrl = object.value(u"update_url"_q).toString();
				info.icon = object.value(u"icon"_q).toString();
				info.apiVersion = object
					.value(u"api_version"_q).toInt(1);
				info.timers = object.value(u"timers"_q).toInt(0);
				info.errors = object.value(u"errors"_q).toInt(0);
				info.lastError = object
					.value(u"last_error"_q).toString();
				for (const auto &req : object.value(u"requires"_q).toArray()) {
					info.requirements.push_back(req.toString());
				}
				for (const auto &perm : object.value(u"permissions"_q).toArray()) {
					info.permissions.push_back(perm.toString());
				}
				info.permissions = NormalizePermissions(info.permissions);
				auto granted = JsonToStringList(grantedObject.value(name));
				if (granted.isEmpty()) {
					granted = JsonToStringList(object.value(u"granted"_q));
				}
				for (const auto &perm : info.permissions) {
					if (granted.contains(perm)) {
						info.grantedPermissions.push_back(perm);
					}
				}
				for (const auto &cmd : object.value(u"commands"_q).toArray()) {
					const auto cmdObject = cmd.toObject();
					auto command = Command();
					command.name = cmdObject.value(u"name"_q).toString();
					command.title = cmdObject.value(u"title"_q).toString();
					if (command.title.isEmpty()) {
						command.title = command.name;
					}
					if (!command.name.isEmpty()) {
						info.commands.push_back(std::move(command));
					}
				}
				for (const auto &menu : object.value(u"menus"_q).toArray()) {
					const auto menuObject = menu.toObject();
					auto entry = MenuItem();
					entry.id = menuObject.value(u"id"_q).toString();
					entry.scope = menuObject.value(u"scope"_q).toString();
					entry.title = menuObject.value(u"title"_q).toString();
					if (entry.title.isEmpty()) {
						entry.title = entry.id;
					}
					if (!entry.id.isEmpty()) {
						info.menus.push_back(std::move(entry));
					}
				}
				for (const auto &setting : object.value(u"settings"_q).toArray()) {
					const auto settingObject = setting.toObject();
					auto field = SettingField();
					field.key = settingObject.value(u"key"_q).toString();
					field.type = settingObject.value(u"type"_q).toString();
					field.title = settingObject.value(u"title"_q).toString();
					field.description
						= settingObject.value(u"description"_q).toString();
					field.placeholder
						= settingObject.value(u"placeholder"_q).toString();
					field.defaultValue = JsonToSettingString(
						settingObject.value(u"default"_q));
					for (const auto &option : settingObject
							.value(u"options"_q)
							.toArray()) {
						const auto optionObject = option.toObject();
						auto value = optionObject.value(u"value"_q).toString();
						if (value.isEmpty()) {
							value = optionObject.value(u"title"_q).toString();
						}
						auto title = optionObject.value(u"title"_q).toString();
						if (title.isEmpty()) {
							title = value;
						}
						if (!value.isEmpty()) {
							field.options.push_back({ value, title });
						}
					}
					if (!field.key.isEmpty()) {
						if (field.title.isEmpty()) {
							field.title = field.key;
						}
						info.settings.push_back(std::move(field));
					}
				}
				const auto valuesObject
					= object.value(u"setting_values"_q).toObject();
				for (auto it = valuesObject.begin();
					it != valuesObject.end();
					++it) {
					info.settingValues.push_back({
						it.key(),
						JsonToSettingString(it.value()) });
				}
				seen.insert(name);
				result.push_back(std::move(info));
			}
		}
	}
	// Plugins present on disk but missing from status.json (host not running
	// or file just dropped into the folder).
	const auto disabled = ReadDisabled();
	for (const auto &name : onDisk) {
		if (!IsSafePluginFile(name) || seen.contains(name)) {
			continue;
		}
		auto info = PluginInfo();
		info.file = name;
		info.name = name.chopped(3);
		info.enabled = !disabled.contains(name);
		result.push_back(std::move(info));
	}
	return result;
}

std::vector<CatalogEntry> Catalog() {
	auto result = std::vector<CatalogEntry>();
	if (ReadCatalogFile(CatalogPath(), &result)) {
		return result;
	}
	if (ReadCatalogFile(BundledCatalogPath(), &result)) {
		return result;
	}
	return {};
}

void RefreshCatalog(Fn<void(bool, const QString &)> done) {
	const auto url = QUrl(QString::fromLatin1(kCatalogUrl));
	auto reply = Network()->get(MakeRequest(url));
	QObject::connect(
		reply,
		&QNetworkReply::finished,
		reply,
		[=] {
			reply->deleteLater();
			const auto fail = [&](const QString &reason) {
				if (done) {
					done(false, reason);
				}
			};
			if (reply->error() != QNetworkReply::NoError) {
				fail(reply->errorString());
				return;
			}
			const auto status = reply
				->attribute(QNetworkRequest::HttpStatusCodeAttribute)
				.toInt();
			if (status != 200) {
				fail(QStringLiteral("сервер вернул код %1").arg(status));
				return;
			}
			const auto data = reply->readAll();
			if (data.size() > kMaxCatalogSize) {
				fail(QStringLiteral("каталог слишком большой"));
				return;
			}
			auto entries = std::vector<CatalogEntry>();
			if (!ParseCatalog(data, &entries)) {
				fail(QStringLiteral("некорректный формат каталога"));
				return;
			}
			if (!WriteFileAtomic(CatalogPath(), data)) {
				fail(QStringLiteral("не удалось сохранить каталог"));
				return;
			}
			if (done) {
				done(true, QString());
			}
		});
}

void InstallPlugin(
		const CatalogEntry &entry,
		Fn<void(bool, const QString &)> done) {
	const auto file = QFileInfo(entry.file).fileName();
	const auto fail = [&](const QString &reason) {
		if (done) {
			done(false, reason);
		}
	};
	if (!IsSafePluginFile(file)) {
		fail(QStringLiteral("некорректное имя файла плагина"));
		return;
	}
	EnsurePluginsDir();
	const auto dest = PluginsDir() + QLatin1Char('/') + file;
	const auto bundled = RuntimePluginsDir() + QLatin1Char('/') + file;
	if (entry.bundled && QFileInfo::exists(bundled)) {
		QFile::remove(dest);
		if (QFile::copy(bundled, dest)) {
			if (done) {
				done(true, QString());
			}
		} else {
			fail(QStringLiteral("не удалось скопировать плагин"));
		}
		return;
	}
	const auto url = QUrl(entry.url);
	if (!url.isValid() || url.scheme() != u"https"_q) {
		fail(QStringLiteral("некорректная ссылка на плагин"));
		return;
	}
	auto reply = Network()->get(MakeRequest(url));
	QObject::connect(
		reply,
		&QNetworkReply::finished,
		reply,
		[=] {
			reply->deleteLater();
			if (reply->error() != QNetworkReply::NoError) {
				fail(reply->errorString());
				return;
			}
			const auto status = reply
				->attribute(QNetworkRequest::HttpStatusCodeAttribute)
				.toInt();
			if (status != 200) {
				fail(QStringLiteral("сервер вернул код %1").arg(status));
				return;
			}
			const auto data = reply->readAll();
			if (data.isEmpty() || data.size() > kMaxPluginSize) {
				fail(QStringLiteral("некорректный размер файла плагина"));
				return;
			}
			if (!WriteFileAtomic(dest, data)) {
				fail(QStringLiteral("не удалось сохранить плагин"));
				return;
			}
			if (done) {
				done(true, QString());
			}
		});
}

bool SetPluginEnabled(const QString &file, bool enabled) {
	if (!IsSafePluginFile(file)) {
		return false;
	}
	auto disabled = ReadDisabled();
	const auto contained = disabled.contains(file);
	if (enabled == !contained) {
		return true;
	}
	if (enabled) {
		disabled.removeAll(file);
	} else {
		disabled.push_back(file);
	}
	return WriteDisabled(disabled);
}

bool RemovePlugin(const QString &file) {
	if (!IsSafePluginFile(file)) {
		return false;
	}
	const auto path = PluginsDir() + QLatin1Char('/') + file;
	const auto removed = QFile::remove(path);
	auto disabled = ReadDisabled();
	if (disabled.removeAll(file) > 0) {
		WriteDisabled(disabled);
	}
	auto permissions = ReadPermissionsObject();
	if (permissions.contains(file)) {
		permissions.remove(file);
		WritePermissionsObject(permissions);
	}
	return removed;
}

QStringList NormalizePermissions(const QStringList &permissions) {
	auto result = QStringList();
	const auto append = [&](const QString &perm) {
		if (!perm.isEmpty() && !result.contains(perm)) {
			result.push_back(perm);
		}
	};
	for (const auto &raw : permissions) {
		const auto name = raw.trimmed().toLower();
		if (name.isEmpty()) {
			continue;
		}
		if (name == u"messages"_q) {
			append(u"messages:read"_q);
			append(u"messages:send"_q);
		} else if (name == u"chats"_q) {
			append(u"chats:read"_q);
		} else if (name == u"files"_q) {
			append(u"files:plugin"_q);
		} else {
			append(name);
		}
	}
	return result;
}

QStringList GrantedPermissions(const QString &file) {
	if (!IsSafePluginFile(file)) {
		return {};
	}
	return JsonToStringList(ReadPermissionsObject().value(file));
}

QStringList MissingPermissions(
		const QStringList &declared,
		const QStringList &granted) {
	auto result = QStringList();
	for (const auto &perm : NormalizePermissions(declared)) {
		if (!granted.contains(perm)) {
			result.push_back(perm);
		}
	}
	return result;
}

bool SetPermission(
		const QString &file,
		const QString &permission,
		bool granted) {
	if (!IsSafePluginFile(file)) {
		return false;
	}
	const auto perm = permission.trimmed().toLower();
	if (!KnownPermissionIds().contains(perm)) {
		return false;
	}
	auto object = ReadPermissionsObject();
	auto list = JsonToStringList(object.value(file));
	if (granted) {
		if (!list.contains(perm)) {
			list.push_back(perm);
		}
	} else {
		list.removeAll(perm);
	}
	if (list.isEmpty()) {
		object.remove(file);
	} else {
		object.insert(file, QJsonArray::fromStringList(list));
	}
	return WritePermissionsObject(object);
}

bool GrantAllPermissions(const QString &file) {
	if (!IsSafePluginFile(file)) {
		return false;
	}
	auto declared = QStringList();
	for (const auto &info : Installed()) {
		if (info.file == file) {
			declared = info.permissions;
			break;
		}
	}
	if (declared.isEmpty()) {
		return true;
	}
	auto object = ReadPermissionsObject();
	object.insert(file, QJsonArray::fromStringList(declared));
	return WritePermissionsObject(object);
}

QString PermissionTitle(const QString &permission) {
	if (permission == u"messages:read"_q) {
		return QStringLiteral("Чтение сообщений");
	} else if (permission == u"messages:send"_q) {
		return QStringLiteral("Отправка сообщений");
	} else if (permission == u"chats:read"_q) {
		return QStringLiteral("Список чатов");
	} else if (permission == u"network"_q) {
		return QStringLiteral("Доступ в интернет");
	} else if (permission == u"files:plugin"_q) {
		return QStringLiteral("Файлы плагина");
	} else if (permission == u"clipboard"_q) {
		return QStringLiteral("Буфер обмена");
	} else if (permission == u"ui"_q) {
		return QStringLiteral("Элементы интерфейса");
	}
	return permission;
}

QString PermissionDescription(const QString &permission) {
	if (permission == u"messages:read"_q) {
		return QStringLiteral(
			"Плагин видит текст и отправителя новых сообщений");
	} else if (permission == u"messages:send"_q) {
		return QStringLiteral(
			"Плагин может отправлять сообщения и автоответы");
	} else if (permission == u"chats:read"_q) {
		return QStringLiteral("Плагин видит список чатов");
	} else if (permission == u"network"_q) {
		return QStringLiteral("Плагин может обращаться к сети");
	} else if (permission == u"files:plugin"_q) {
		return QStringLiteral("Плагин может читать и писать свои файлы");
	} else if (permission == u"clipboard"_q) {
		return QStringLiteral("Плагин может использовать буфер обмена");
	} else if (permission == u"ui"_q) {
		return QStringLiteral(
			"Плагин может добавлять кнопки и пункты меню");
	}
	return QString();
}

void TriggerCommand(const QString &file, const QString &command) {
	if (!IsSafePluginFile(file) || command.isEmpty()) {
		return;
	}
	nlohmann::json j;
	j["type"] = "action";
	j["plugin"] = file.toStdString();
	j["name"] = command.toStdString();
	WriteEvent(QString::fromStdString(j.dump()));
}

void OpenPluginsFolder() {
	EnsurePluginsDir();
	QDesktopServices::openUrl(QUrl::fromLocalFile(PluginsDir()));
}

void OpenHostLog() {
	auto file = QFile(HostLogPath());
	if (!file.exists()) {
		QDir().mkpath(FeatureRoot());
		file.open(QIODevice::WriteOnly | QIODevice::Truncate);
		file.close();
	}
	QDesktopServices::openUrl(QUrl::fromLocalFile(HostLogPath()));
}

void InstallPluginFile(const QString &path) {
	if (path.isEmpty()) {
		return;
	}
	nlohmann::json j;
	j["type"] = "install_package";
	j["path"] = path.toStdString();
	WriteEvent(QString::fromStdString(j.dump()));
}

void CheckPluginUpdates(const QString &file) {
	nlohmann::json j;
	j["type"] = "check_update";
	j["plugin"] = IsSafePluginFile(file) ? file.toStdString() : std::string();
	WriteEvent(QString::fromStdString(j.dump()));
}

void OpenPluginConsole(const QString &file) {
	if (!IsSafePluginFile(file)) {
		return;
	}
	auto box = Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(QStringLiteral("Консоль: ") + file));
		box->setWidth(st::boxWidth);
		const auto input = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(QStringLiteral("Код Python: event, vgx, storage")),
				QString()),
			st::boxRowPadding);
		box->addButton(rpl::single(QStringLiteral("Выполнить")), [=] {
			const auto code = input->getLastText();
			if (code.trimmed().isEmpty()) {
				return;
			}
			nlohmann::json j;
			j["type"] = "repl";
			j["plugin"] = file.toStdString();
			j["code"] = code.toStdString();
			WriteEvent(QString::fromStdString(j.dump()));
			input->setText(QString());
		});
		box->addButton(rpl::single(QStringLiteral("Закрыть")), [=] {
			box->closeBox();
		});
		box->setFocusCallback([=] {
			input->setFocusFast();
		});
	});
	Ui::show(std::move(box));
}

void ShowPluginLog(const QString &file) {
	auto fileFilter = QString();
	if (IsSafePluginFile(file)) {
		fileFilter = file.chopped(3);
	}
	auto lines = QStringList();
	auto input = QFile(HostLogPath());
	if (input.open(QIODevice::ReadOnly)) {
		const auto all = QString::fromUtf8(input.readAll())
			.split(QLatin1Char('\n'));
		input.close();
		for (const auto &line : all) {
			if (line.isEmpty()) {
				continue;
			}
			if (!fileFilter.isEmpty()
				&& !line.contains(fileFilter, Qt::CaseInsensitive)) {
				continue;
			}
			lines.push_back(line.size() > 800
				? line.left(800) + QStringLiteral("…")
				: line);
		}
	}
	constexpr auto kMaxLines = 500;
	if (lines.size() > kMaxLines) {
		lines = lines.mid(lines.size() - kMaxLines);
	}
	ShowPluginText(
		file.isEmpty()
			? QStringLiteral("Лог плагинов")
			: QStringLiteral("Лог: ") + file,
		lines.isEmpty()
			? QStringLiteral("(лог пуст)")
			: lines.join(QLatin1Char('\n')));
}

namespace {

QString ChatTypeName(const PeerData *peer) {
	return peer->isUser()
		? QStringLiteral("private")
		: (peer->isChat()
			? QStringLiteral("group")
			: (peer->isMegagroup()
				? QStringLiteral("supergroup")
				: QStringLiteral("channel")));
}

QString EntityTypeName(EntityType type) {
	switch (type) {
	case EntityType::Url: return QStringLiteral("url");
	case EntityType::CustomUrl: return QStringLiteral("text_url");
	case EntityType::Email: return QStringLiteral("email");
	case EntityType::Hashtag: return QStringLiteral("hashtag");
	case EntityType::Cashtag: return QStringLiteral("cashtag");
	case EntityType::Mention: return QStringLiteral("mention");
	case EntityType::MentionName: return QStringLiteral("mention_name");
	case EntityType::CustomEmoji: return QStringLiteral("custom_emoji");
	case EntityType::BotCommand: return QStringLiteral("bot_command");
	case EntityType::MediaTimestamp: return QStringLiteral("media_timestamp");
	case EntityType::Phone: return QStringLiteral("phone");
	case EntityType::BankCard: return QStringLiteral("bank_card");
	case EntityType::Bold: return QStringLiteral("bold");
	case EntityType::Semibold: return QStringLiteral("semibold");
	case EntityType::Italic: return QStringLiteral("italic");
	case EntityType::Underline: return QStringLiteral("underline");
	case EntityType::StrikeOut: return QStringLiteral("strike");
	case EntityType::Code: return QStringLiteral("code");
	case EntityType::Pre: return QStringLiteral("pre");
	case EntityType::Blockquote: return QStringLiteral("blockquote");
	case EntityType::Spoiler: return QStringLiteral("spoiler");
	case EntityType::Subscript: return QStringLiteral("subscript");
	case EntityType::Superscript: return QStringLiteral("superscript");
	case EntityType::Marked: return QStringLiteral("marked");
	case EntityType::FormattedDate: return QStringLiteral("date");
	default: return QString::number(static_cast<int>(type));
	}
}

QString MediaTypeName(const HistoryItem *item) {
	const auto media = item->media();
	if (!media) {
		return QString();
	}
	if (media->photo()) {
		return QStringLiteral("photo");
	} else if (media->poll()) {
		return QStringLiteral("poll");
	} else if (media->todolist()) {
		return QStringLiteral("todo");
	} else if (const auto document = media->document()) {
		if (document->sticker()) {
			return QStringLiteral("sticker");
		} else if (document->isVoiceMessage()) {
			return QStringLiteral("voice");
		} else if (document->isVideoMessage()) {
			return QStringLiteral("video_message");
		} else if (document->isAnimation() || document->isGifv()) {
			return QStringLiteral("animation");
		} else if (document->isVideoFile()) {
			return QStringLiteral("video");
		} else if (document->isSong() || document->isAudioFile()) {
			return QStringLiteral("audio");
		}
		return QStringLiteral("document");
	} else if (media->location()) {
		return QStringLiteral("location");
	} else if (media->sharedContact()) {
		return QStringLiteral("contact");
	} else if (media->webpage()) {
		return QStringLiteral("webpage");
	} else if (media->game()) {
		return QStringLiteral("game");
	} else if (media->call()) {
		return QStringLiteral("call");
	}
	return QStringLiteral("media");
}

nlohmann::json BuildItemJson(const HistoryItem *item, const QString &type) {
	const auto peer = item->history()->peer;
	const auto &originalText = item->originalText();
	const auto from = item->from();
	nlohmann::json j;
	j["type"] = type;
	j["chat_id"] = peer->id.value;
	j["text"] = originalText.text;
	j["item_id"] = item->id.bare;
	j["message_id"] = item->id.bare;
	j["is_channel"] = peer->isChannel();
	j["chat_type"] = ChatTypeName(peer).toStdString();
	j["from_id"] = from->id.value;
	j["from_name"] = from->name().toStdString();
	j["is_outgoing"] = item->out();
	j["date"] = item->date();
	j["has_media"] = (item->media() != nullptr);
	if (const auto mediaType = MediaTypeName(item); !mediaType.isEmpty()) {
		j["media_type"] = mediaType.toStdString();
	}
	if (const auto replyTo = item->replyToId()) {
		j["reply_to"] = replyTo.bare;
	}
	if (const auto rootId = item->topicRootId()) {
		j["topic_root_id"] = rootId.bare;
	}
	if (!originalText.entities.isEmpty()) {
		auto entities = nlohmann::json::array();
		for (const auto &entity : originalText.entities) {
			auto entry = nlohmann::json::object();
			entry["type"] = EntityTypeName(entity.type()).toStdString();
			entry["offset"] = entity.offset();
			entry["length"] = entity.length();
			if (!entity.data().isEmpty()) {
				entry["data"] = entity.data().toStdString();
			}
			entities.push_back(std::move(entry));
		}
		j["entities"] = std::move(entities);
	}
	return j;
}

nlohmann::json BuildChatJson(const History *history, const QString &type) {
	const auto peer = history->peer;
	nlohmann::json j;
	j["type"] = type;
	j["chat_id"] = peer->id.value;
	j["chat_type"] = ChatTypeName(peer).toStdString();
	j["name"] = peer->name().toStdString();
	j["is_channel"] = peer->isChannel();
	j["is_user"] = peer->isUser();
	return j;
}

} // namespace

void NotifyItem(const HistoryItem *item) {
	if (!item) {
		return;
	}
	const auto type = item->originalText().text.isEmpty()
		? QStringLiteral("item")
		: QStringLiteral("message");
	WriteEvent(QString::fromStdString(BuildItemJson(item, type).dump()));
}

void NotifyMessage(const HistoryItem *item) {
	NotifyItem(item);
}

void NotifyEdited(const HistoryItem *item) {
	if (!item) {
		return;
	}
	WriteEvent(QString::fromStdString(
		BuildItemJson(item, u"edit"_q).dump()));
}

void NotifyDeleted(const HistoryItem *item) {
	if (!item) {
		return;
	}
	WriteEvent(QString::fromStdString(
		BuildItemJson(item, u"delete"_q).dump()));
}

void NotifyReaction(const HistoryItem *item, const QString &emoji) {
	if (!item) {
		return;
	}
	auto j = BuildItemJson(item, u"reaction"_q);
	j["emoji"] = emoji.toStdString();
	auto list = nlohmann::json::array();
	for (const auto &reaction : item->reactionsWithLocal()) {
		auto entry = nlohmann::json::object();
		const auto value = reaction.id.emoji();
		entry["emoji"] = (value.isEmpty()
			? QString::number(reaction.id.custom())
			: value).toStdString();
		entry["count"] = reaction.count;
		entry["my"] = reaction.my;
		list.push_back(std::move(entry));
	}
	j["reactions"] = std::move(list);
	WriteEvent(QString::fromStdString(j.dump()));
}

void NotifyChatOpened(const History *history) {
	if (!history) {
		return;
	}
	WriteEvent(QString::fromStdString(
		BuildChatJson(history, u"chat_open"_q).dump()));
}

void NotifyChatClosed(const History *history) {
	if (!history) {
		return;
	}
	WriteEvent(QString::fromStdString(
		BuildChatJson(history, u"chat_close"_q).dump()));
}

void NotifyNotification(const HistoryItem *item) {
	if (!item) {
		return;
	}
	WriteEvent(QString::fromStdString(
		BuildItemJson(item, u"notification"_q).dump()));
}

QString SettingValue(
		const PluginInfo &info,
		const QString &key,
		const QString &fallback) {
	for (const auto &[name, value] : info.settingValues) {
		if (name == key) {
			return value;
		}
	}
	return fallback;
}

void SetPluginSetting(
		const QString &file,
		const QString &key,
		const QString &value) {
	if (!IsSafePluginFile(file) || key.isEmpty()) {
		return;
	}
	EnsureDirs();
	nlohmann::json j;
	j["plugin"] = file.toStdString();
	j["key"] = key.toStdString();
	j["value"] = value.toStdString();
	const auto name = QStringLiteral("setting_%1_%2.json")
		.arg(QCoreApplication::applicationPid())
		.arg(S().eventCounter.fetch_add(1));
	(void)WriteFileAtomic(
		SendDir() + QLatin1Char('/') + name,
		QString::fromStdString(j.dump()).toUtf8());
}

void AddContextMenuItems(Ui::PopupMenu *menu, const HistoryItem *item) {
	if (!menu || !item || !item->isRegular()) {
		return;
	}
	auto entries = std::vector<std::pair<QString, MenuItem>>();
	for (const auto &info : Installed()) {
		if (!info.enabled || !info.loaded) {
			continue;
		}
		if (!info.permissions.contains(u"ui"_q)
			|| !info.grantedPermissions.contains(u"ui"_q)) {
			continue;
		}
		for (const auto &entry : info.menus) {
			if (entry.scope.isEmpty() || entry.scope == u"message"_q) {
				entries.push_back({ info.file, entry });
			}
		}
	}
	if (entries.empty()) {
		return;
	}
	const auto session = &item->history()->session();
	const auto itemId = item->fullId();
	auto submenu = std::make_unique<Ui::PopupMenu>(
		menu->parentWidget(),
		menu->st());
	for (const auto &[file, entry] : entries) {
		const auto pluginFile = file;
		const auto menuId = entry.id;
		submenu->addAction(entry.title, [=] {
			if (const auto current = session->data().message(itemId)) {
				auto j = BuildItemJson(current, u"menu"_q);
				j["plugin"] = pluginFile.toStdString();
				j["item"] = menuId.toStdString();
				WriteEvent(QString::fromStdString(j.dump()));
			}
		});
	}
	menu->addAction(
		u"Плагины"_q,
		std::move(submenu),
		&st::menuIconGroupReactions);
}

void Init() {
	if (const auto app = QCoreApplication::instance()) {
		QObject::connect(app, &QCoreApplication::aboutToQuit, [] {
			Stop();
		});
	}
	QTimer::singleShot(1500, [] {
		if (AyuSettings::getInstance().pluginApiEnabled()) {
			Start();
		}
	});
}

void OnEnabledChanged() {
	if (AyuSettings::getInstance().pluginApiEnabled()) {
		Start();
	} else {
		Stop();
	}
}

void Restart() {
	Stop();
	if (AyuSettings::getInstance().pluginApiEnabled()) {
		Start();
	}
}

rpl::producer<QString> StatusValue() {
	return S().status.value();
}

const QString &Status() {
	return S().status.current();
}

} // namespace AyuFeatures::Plugin
