// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/features/plugin/plugin.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "base/debug_log.h"
#include "data/data_msg_id.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "history/history.h"
#include "main/main_session.h"
#include "ayu/ayu_settings.h"
#include "ayu/libs/json.hpp"
#include "core/application.h"
#include "core/version.h"
#include "history/history_item.h"
#include "window/window_controller.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QProcess>
#include <QSet>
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
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		LOG(("Plugin: cannot write event file %1").arg(path));
		return;
	}
	const auto data = json.toUtf8();
	if (file.write(data) != data.size()) {
		LOG(("Plugin: short write for %1").arg(path));
	}
	file.close();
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
	KillProcess();
	SetStatus(QStringLiteral("Плагины выключены"));
}

void SendRequest(uint64 chatId, const QString &text) {
	if (const auto window = Core::App().activeWindow()) {
		if (const auto session = window->maybeSession()) {
			const auto history = session->data().history(PeerId(PeerIdHelper(chatId)));
			auto message = Api::MessageToSend(Api::SendAction(history));
			message.textWithTags = { text, TextWithTags::Tags() };
			session->api().sendMessage(std::move(message));
		}
	}
}

void PollSendRequests() {
	const auto dir = SendDir();
	const auto list = QDir(dir).entryList(QStringList{"req_*.json"});
	for (const auto &name : list) {
		const auto path = dir + QLatin1Char('/') + name;
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			continue;
		}
		const auto data = file.readAll();
		file.close();
		try {
			const auto jsonText = QString::fromUtf8(data).trimmed().toStdString();
			const auto j = nlohmann::json::parse(jsonText);
			const auto chatId = j.value("chat_id", static_cast<uint64>(0));
			const auto text = j.value("text", QString());
			SendRequest(chatId, text);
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
				for (const auto &perm : object.value(u"permissions"_q).toArray()) {
					info.permissions.push_back(perm.toString());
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
	return removed;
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

void NotifyItem(const HistoryItem *item) {
	if (!item) {
		return;
	}
	const auto history = item->history();
	const auto peer = history->peer;
	const auto text = item->originalText().text;
	const auto isChannel = peer->isChannel();
	const auto type = text.isEmpty()
		? QStringLiteral("item")
		: QStringLiteral("message");
	nlohmann::json j;
	j["type"] = type;
	j["chat_id"] = peer->id.value;
	j["text"] = text;
	j["item_id"] = item->id.bare;
	j["is_channel"] = isChannel;
	WriteEvent(QString::fromStdString(j.dump()));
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
