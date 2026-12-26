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
#include "history/history_item.h"
#include "window/window_controller.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTimer>

namespace AyuFeatures::Plugin {
namespace {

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

[[nodiscard]] QString HostLogPath() {
	return FeatureRoot() + QLatin1Char('/') + QLatin1String("host.log");
}

[[nodiscard]] QString PluginsDir() {
	const auto dir = AyuSettings::getInstance().pluginDir();
	if (!dir.isEmpty()) {
		return dir;
	}
	return cWorkingDir() + QLatin1Char('/') + QLatin1String("plugins");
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
		+ QStringLiteral(".json");
	const auto path = EventsDir() + QLatin1Char('/') + name;
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		LOG(("Plugin: cannot write event file %1").arg(path));
		return;
	}
	if (file.write(json.toUtf8()) != json.size()) {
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
	const auto python = cWorkingDir() + QLatin1Char('/') + QLatin1String("proxy_runtime/python/python.exe");
	if (!QFileInfo::exists(python)) {
		SetStatus(QStringLiteral("Ошибка: встроенный рантайм не найден"));
		return;
	}
	EnsureDirs();
	KillProcess();
	auto process = new QProcess();
	state.process = process;
	process->setProgram(python);
	const auto runtimeRoot = cWorkingDir() + QLatin1Char('/') + QLatin1String("proxy_runtime");
	const auto bootstrap = QStringLiteral(
		"import sys; sys.path.insert(0, r'%1'); import vgx_plugin; vgx_plugin.main()")
		.arg(runtimeRoot);
	process->setArguments({
		"-c", bootstrap,
		"--events-dir", EventsDir(),
		"--send-dir", SendDir(),
		"--plugins", PluginsDir(),
		"--channel-log", ChannelLogPath(),
		"--log", HostLogPath(),
	});
	process->setStandardOutputFile(HostLogPath());
	process->setStandardErrorFile(HostLogPath());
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

} // namespace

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
