// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/vgx_update.h"

#include "ayu/ayu_settings.h"
#include "core/application.h"
#include "core/version.h"
#include "settings.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/show.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonParseError>
#include <QtCore/QProcess>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <algorithm>
#include <memory>
#include <vector>

#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#include <shellapi.h>
#endif

namespace VgxUpdate {
namespace {

constexpr auto kMaxFeedSize = 1024 * 1024; // 1 MiB is plenty for update.json.
constexpr auto kFeedTimeoutMs = 20000;
constexpr auto kDownloadTimeoutMs = 60000;
constexpr auto kMaxRedirects = 5;
constexpr auto kStartupDelayMs = 6000;
constexpr auto kStartupRetryMs = 3000;
constexpr auto kStartupMaxRetries = 20;
constexpr auto kPeriodicCheckMs = 6 * 60 * 60 * 1000; // 6 hours between background checks.

struct UpdateInfo {
	QString version;
	QString url;
	QString sha256;
	QString notes;
};

[[nodiscard]] QString CurrentVersion() {
	return QString::fromLatin1(AppVersionStr);
}

[[nodiscard]] std::vector<int> VersionParts(QString value) {
	value = value.trimmed();
	if (value.startsWith('v', Qt::CaseInsensitive)) {
		value.remove(0, 1);
	}
	std::vector<int> result;
	for (const auto &part : value.split('.')) {
		auto digits = 0;
		while (digits < part.size() && part[digits].isDigit()) {
			++digits;
		}
		result.push_back(part.left(digits).toInt());
	}
	return result;
}

[[nodiscard]] int CompareVersions(const QString &left, const QString &right) {
	const auto leftParts = VersionParts(left);
	const auto rightParts = VersionParts(right);
	const auto count = std::max(leftParts.size(), rightParts.size());
	for (std::size_t i = 0; i != count; ++i) {
		const auto a = (i < leftParts.size()) ? leftParts[i] : 0;
		const auto b = (i < rightParts.size()) ? rightParts[i] : 0;
		if (a != b) {
			return (a < b) ? -1 : 1;
		}
	}
	return 0;
}

[[nodiscard]] bool IsHexSha256(const QString &value) {
	if (value.size() != 64) {
		return false;
	}
	for (const auto ch : value) {
		const auto digit = (ch >= '0' && ch <= '9')
			|| (ch >= 'a' && ch <= 'f')
			|| (ch >= 'A' && ch <= 'F');
		if (!digit) {
			return false;
		}
	}
	return true;
}

[[nodiscard]] bool IsAllowedUpdateUrl(const QUrl &url) {
	if (!url.isValid() || url.scheme() != u"https"_q || url.host().isEmpty()) {
		return false;
	}
	const auto host = url.host().toLower();
	return (host == u"github.com"_q)
		|| host.endsWith(u".github.com"_q)
		|| host.endsWith(u".githubusercontent.com"_q);
}

[[nodiscard]] bool ParseFeed(
		const QByteArray &data,
		UpdateInfo *info,
		QString *error) {
	if (data.size() > kMaxFeedSize) {
		*error = u"Файл обновлений слишком большой."_q;
		return false;
	}
	QJsonParseError parseError{};
	const auto document = QJsonDocument::fromJson(data, &parseError);
	if (parseError.error != QJsonParseError::NoError
		|| !document.isObject()) {
		*error = u"Файл обновлений повреждён."_q;
		return false;
	}
	const auto object = document.object();
	info->version = object.value(u"version"_q).toString().trimmed();
	info->url = object.value(u"url"_q).toString().trimmed();
	info->sha256 = object.value(u"sha256"_q).toString().trimmed();
	info->notes = object.value(u"notes"_q).toString().trimmed();

	if (info->version.isEmpty() || VersionParts(info->version).empty()) {
		*error = u"В файле обновлений не указана версия."_q;
		return false;
	}
	if (!IsAllowedUpdateUrl(QUrl(info->url))) {
		*error = u"В файле обновлений указана недопустимая ссылка."_q;
		return false;
	}
	if (!IsHexSha256(info->sha256)) {
		*error = u"В файле обновлений указана некорректная контрольная сумма."_q;
		return false;
	}
	info->sha256 = info->sha256.toLower();
	return true;
}

[[nodiscard]] QString FileSha256(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return {};
	}
	auto hash = QCryptographicHash(QCryptographicHash::Sha256);
	while (true) {
		const auto chunk = file.read(1024 * 1024);
		if (chunk.isEmpty()) {
			break;
		}
		hash.addData(chunk);
	}
	if (file.error() != QFileDevice::NoError) {
		return {};
	}
	return QString::fromLatin1(hash.result().toHex());
}

class Manager final : public QObject {
public:
	Manager();

	bool check(bool interactive);
	void startAutoCheck();
	void scheduleAutoCheck(int delayMs);

private:
	void checkFinished();
	void showInform(const QString &text) const;
	void showFound(const UpdateInfo &info);
	void startDownload(const UpdateInfo &info, bool interactive);
	void downloadReadyRead();
	void downloadFinished();
	void finishDownloadSuccess();
	void promptRestart(const UpdateInfo &info, const QString &path);
	void applyDownloaded(const UpdateInfo &info, const QString &sourcePath);
	void failApply(const QString &error);
	void cleanupDownload();
	void clearDownloadState();
	[[nodiscard]] QNetworkRequest makeRequest(
		const QUrl &url,
		int timeoutMs) const;

	QNetworkAccessManager _network;
	QNetworkReply *_reply = nullptr;
	QTimer _periodicTimer;

	bool _interactive = false;
	bool _checking = false;
	bool _downloading = false;
	bool _downloadFailed = false;
	QString _downloadError;
	int _autoRetries = 0;

	UpdateInfo _update;
	std::unique_ptr<QFile> _file;
	std::unique_ptr<QCryptographicHash> _hash;
	QString _partPath;
	QString _finalPath;
};

Manager &Instance() {
	static auto instance = new Manager();
	return *instance;
}

Manager::Manager() {
	_periodicTimer.setSingleShot(true);
	connect(&_periodicTimer, &QTimer::timeout, this, [this] {
		if (!AyuSettings::getInstance().vgxAutoUpdate()) {
			return;
		}
		if (_checking || _downloading) {
			_periodicTimer.start(kPeriodicCheckMs);
			return;
		}
		check(false);
	});
}

QNetworkRequest Manager::makeRequest(const QUrl &url, int timeoutMs) const {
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
		u"VgxGram/"_q + CurrentVersion());
	request.setTransferTimeout(timeoutMs);
	return request;
}

void Manager::showInform(const QString &text) const {
	if (const auto window = Core::App().activeWindow()) {
		window->uiShow()->showBox(Ui::MakeInformBox(text));
	}
}

bool Manager::check(bool interactive) {
	if (_downloading) {
		if (interactive) {
			showInform(u"Обновление уже загружается."_q);
		}
		return false;
	}
	if (_checking) {
		if (interactive) {
			showInform(u"Проверка обновлений уже выполняется."_q);
		}
		return false;
	}

	_interactive = interactive;
	const auto configured = AyuSettings::getInstance().vgxUpdateFeedUrl().trimmed();
	const auto url = QUrl(configured.isEmpty()
		? QString::fromLatin1(kDefaultFeedUrl)
		: configured);
	if (!url.isValid() || url.scheme() != u"https"_q) {
		if (interactive) {
			showInform(u"Некорректный адрес канала обновлений."_q);
		}
		return false;
	}

	_checking = true;
	_reply = _network.get(makeRequest(url, kFeedTimeoutMs));
	connect(_reply, &QNetworkReply::finished, this, [this] {
		checkFinished();
	});
	if (!_reply) {
		_checking = false;
		return false;
	}
	return true;
}

void Manager::scheduleAutoCheck(int delayMs) {
	QTimer::singleShot(delayMs, this, [this] {
		if (!AyuSettings::getInstance().vgxAutoUpdate()) {
			return;
		}
		if (!Core::App().activeWindow()) {
			if (--_autoRetries > 0) {
				scheduleAutoCheck(kStartupRetryMs);
			}
			return;
		}
		check(false);
	});
}

void Manager::startAutoCheck() {
	_autoRetries = kStartupMaxRetries;
	scheduleAutoCheck(kStartupDelayMs);
}

void Manager::checkFinished() {
	auto reply = _reply;
	_reply = nullptr;
	_checking = false;
	if (!reply) {
		return;
	}
	reply->deleteLater();

	const auto interactive = _interactive;
	if (!interactive) {
		_periodicTimer.start(kPeriodicCheckMs);
	}
	const auto failed = [&](const QString &reason) {
		if (interactive) {
			showInform(u"Не удалось проверить обновления: "_q + reason);
		}
	};

	if (reply->error() != QNetworkReply::NoError) {
		failed(reply->errorString());
		return;
	}
	const auto status = reply
		->attribute(QNetworkRequest::HttpStatusCodeAttribute)
		.toInt();
	if (status == 404) {
		failed(u"файл обновлений не найден на GitHub Releases."_q);
		return;
	}
	if (status != 200) {
		failed(u"сервер вернул код "_q
			+ QString::number(status)
			+ u"."_q);
		return;
	}

	const auto data = reply->readAll();
	UpdateInfo info;
	QString parseError;
	if (!ParseFeed(data, &info, &parseError)) {
		failed(parseError);
		return;
	}

	const auto comparison = CompareVersions(info.version, CurrentVersion());
	if (comparison <= 0) {
		if (interactive) {
			showInform(u"У вас последняя версия VgxGram ("_q
				+ CurrentVersion()
				+ u")."_q);
		}
		return;
	}
	if (interactive) {
		showFound(info);
	} else {
		startDownload(info, false);
	}
}

void Manager::showFound(const UpdateInfo &info) {
	const auto window = Core::App().activeWindow();
	if (!window) {
		return;
	}
	auto text = u"Доступна новая версия VgxGram "_q
		+ info.version
		+ u" (у вас "_q
		+ CurrentVersion()
		+ u")."_q;
	if (!info.notes.isEmpty()) {
		text += u"\n\n"_q + info.notes;
	}
	text += u"\n\nСкачать и установить обновление сейчас?"_q;

	const auto infoCopy = info;
	window->uiShow()->showBox(Ui::MakeConfirmBox({
		.text = text,
		.confirmed = [this, infoCopy] {
			startDownload(infoCopy, true);
		},
		.confirmText = u"Установить"_q,
		.cancelText = u"Позже"_q,
	}));
}

void Manager::startDownload(const UpdateInfo &info, bool interactive) {
	if (_downloading) {
		return;
	}
	_interactive = interactive;
	_update = info;

	const auto directory = cWorkingDir() + u"tupdates/"_q;
	if (!QDir().mkpath(directory)) {
		failApply(u"Не удалось создать папку для обновления."_q);
		return;
	}
	_finalPath = directory
		+ u"VgxGram-"_q
		+ info.version
		+ u".exe"_q;
	if (QFile::exists(_finalPath) && FileSha256(_finalPath) == info.sha256) {
		// Already downloaded and verified on an earlier pass; do not pull 200+ MiB twice.
		if (_interactive) {
			applyDownloaded(info, _finalPath);
		} else {
			promptRestart(info, _finalPath);
		}
		return;
	}
	_downloading = true;
	_downloadFailed = false;
	_downloadError.clear();
	_partPath = _finalPath + u".part"_q;
	QFile::remove(_partPath);

	_file = std::make_unique<QFile>(_partPath);
	if (!_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		cleanupDownload();
		_downloading = false;
		failApply(u"Не удалось создать файл обновления."_q);
		return;
	}
	_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);

	if (const auto window = Core::App().activeWindow()) {
		if (const auto controller = window->sessionController()) {
			controller->showToast(
				u"Загрузка обновления VgxGram "_q + info.version + u"..."_q);
		}
	}

	_reply = _network.get(makeRequest(QUrl(info.url), kDownloadTimeoutMs));
	if (!_reply) {
		cleanupDownload();
		_downloading = false;
		failApply(u"Не удалось начать загрузку обновления."_q);
		return;
	}
	connect(_reply, &QNetworkReply::readyRead, this, [this] {
		downloadReadyRead();
	});
	connect(_reply, &QNetworkReply::finished, this, [this] {
		downloadFinished();
	});
}

void Manager::downloadReadyRead() {
	if (!_reply || _downloadFailed || !_file || !_hash) {
		return;
	}
	const auto chunk = _reply->readAll();
	if (chunk.isEmpty()) {
		return;
	}
	_hash->addData(chunk);
	if (_file->write(chunk) != chunk.size()) {
		_downloadFailed = true;
		_downloadError = u"Не удалось записать файл обновления на диск."_q;
		_reply->abort();
	}
}

void Manager::downloadFinished() {
	auto reply = _reply;
	_reply = nullptr;
	if (reply) {
		reply->deleteLater();
	}
	if (_downloadFailed) {
		const auto error = _downloadError;
		cleanupDownload();
		_downloading = false;
		failApply(error);
		return;
	}
	if (!reply) {
		cleanupDownload();
		_downloading = false;
		failApply(u"Загрузка обновления была прервана."_q);
		return;
	}
	if (reply->error() != QNetworkReply::NoError) {
		const auto error = reply->errorString();
		cleanupDownload();
		_downloading = false;
		failApply(u"Ошибка загрузки обновления: "_q + error);
		return;
	}
	const auto status = reply
		->attribute(QNetworkRequest::HttpStatusCodeAttribute)
		.toInt();
	if (status != 200) {
		cleanupDownload();
		_downloading = false;
		failApply(u"Сервер обновлений вернул код "_q
			+ QString::number(status)
			+ u"."_q);
		return;
	}
	if (_file && _hash) {
		const auto tail = reply->readAll();
		if (!tail.isEmpty()) {
			_hash->addData(tail);
			if (_file->write(tail) != tail.size()) {
				cleanupDownload();
				_downloading = false;
				failApply(u"Не удалось записать файл обновления на диск."_q);
				return;
			}
		}
	}
	finishDownloadSuccess();
}

void Manager::finishDownloadSuccess() {
	if (!_file || !_hash) {
		cleanupDownload();
		_downloading = false;
		failApply(u"Загрузка обновления неожиданно прервалась."_q);
		return;
	}
	_file->flush();
	_file->close();
	_file.reset();

	const auto actual = QString::fromLatin1(_hash->result().toHex());
	_hash.reset();
	if (actual != _update.sha256) {
		QFile::remove(_partPath);
		cleanupDownload();
		_downloading = false;
		failApply(u"Контрольная сумма загруженного файла не совпадает. "_q
			u"Обновление отменено."_q);
		return;
	}

	QFile::remove(_finalPath);
	if (!QFile::rename(_partPath, _finalPath)) {
		cleanupDownload();
		_downloading = false;
		failApply(u"Не удалось сохранить файл обновления."_q);
		return;
	}
	const auto info = _update;
	const auto path = _finalPath;
	_partPath.clear();
	_finalPath.clear();
	_downloading = false;
	if (_interactive) {
		applyDownloaded(info, path);
	} else {
		promptRestart(info, path);
	}
}

void Manager::cleanupDownload() {
	if (_file) {
		_file->close();
		_file.reset();
	}
	_hash.reset();
	if (!_partPath.isEmpty()) {
		QFile::remove(_partPath);
	}
	_partPath.clear();
	_finalPath.clear();
	_downloadFailed = false;
	_downloadError.clear();
}

void Manager::clearDownloadState() {
	_update = UpdateInfo{};
}

void Manager::failApply(const QString &error) {
	if (_interactive) {
		showInform(error);
	}
	clearDownloadState();
}

void Manager::promptRestart(const UpdateInfo &info, const QString &path) {
	const auto window = Core::App().activeWindow();
	if (!window) {
		// The verified file stays in tupdates/; the next check picks it up without re-downloading.
		return;
	}
	auto text = u"Обновление VgxGram "_q
		+ info.version
		+ u" загружено и проверено."_q;
	if (!info.notes.isEmpty()) {
		text += u"\n\n"_q + info.notes;
	}
	text += u"\n\nПерезапустить VgxGram, чтобы установить обновление сейчас?"_q;
	const auto infoCopy = info;
	const auto pathCopy = path;
	window->uiShow()->showBox(Ui::MakeConfirmBox({
		.text = text,
		.confirmed = [this, infoCopy, pathCopy] {
			applyDownloaded(infoCopy, pathCopy);
		},
		.confirmText = u"Перезапустить"_q,
		.cancelText = u"Позже"_q,
	}));
}

void Manager::applyDownloaded(const UpdateInfo &info, const QString &sourcePath) {
#ifdef Q_OS_WIN
	const auto exeDir = cExeDir();
	const auto target = QDir::toNativeSeparators(exeDir + cExeName());
	const auto source = QDir::toNativeSeparators(sourcePath);

	const auto probePath = exeDir + u".vgx_write_test"_q;
	auto writable = false;
	{
		QFile probe(probePath);
		if (probe.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			writable = true;
			probe.close();
			probe.remove();
		}
	}
	if (!writable) {
		QFile::remove(sourcePath);
		failApply(u"Папка с VgxGram защищена от записи. Запустите VgxGram "_q
			u"от имени администратора или переместите его в папку, "_q
			u"доступную для записи."_q);
		return;
	}

	const auto scriptDir = cWorkingDir() + u"tupdates/"_q;
	QDir().mkpath(scriptDir);
	const auto scriptPath = scriptDir + u"apply_update.cmd"_q;
	auto script = QFile(scriptPath);
	if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		QFile::remove(sourcePath);
		failApply(u"Не удалось создать сценарий обновления."_q);
		return;
	}

	QString content;
	content += u"@echo off\r\n"_q;
	content += u"setlocal EnableExtensions\r\n"_q;
	content += u"set \"PID="_q + QString::number(QCoreApplication::applicationPid()) + u"\"\r\n"_q;
	content += u"set \"SRC="_q + source + u"\"\r\n"_q;
	content += u"set \"DST="_q + target + u"\"\r\n"_q;
	content += u":waitproc\r\n"_q;
	content += u"tasklist /FI \"PID eq %PID%\" /NH 2>nul | find \"%PID%\" >nul\r\n"_q;
	content += u"if errorlevel 1 goto copyloop\r\n"_q;
	content += u"ping -n 2 127.0.0.1 >nul\r\n"_q;
	content += u"goto waitproc\r\n"_q;
	content += u":copyloop\r\n"_q;
	content += u"set \"TRIES=0\"\r\n"_q;
	content += u":retry\r\n"_q;
	content += u"copy /Y \"%SRC%\" \"%DST%\" >nul 2>&1\r\n"_q;
	content += u"if not errorlevel 1 goto run\r\n"_q;
	content += u"set /a TRIES+=1\r\n"_q;
	content += u"if %TRIES% GEQ 30 goto giveup\r\n"_q;
	content += u"ping -n 2 127.0.0.1 >nul\r\n"_q;
	content += u"goto retry\r\n"_q;
	content += u":run\r\n"_q;
	content += u"start \"\" \"%DST%\"\r\n"_q;
	content += u"del \"%SRC%\" >nul 2>&1\r\n"_q;
	content += u"del \"%~f0\" >nul 2>&1\r\n"_q;
	content += u"exit /b 0\r\n"_q;
	content += u":giveup\r\n"_q;
	content += u"del \"%~f0\" >nul 2>&1\r\n"_q;
	content += u"exit /b 1\r\n"_q;

	const auto bytes = content.toUtf8();
	if (script.write(bytes) != bytes.size()) {
		script.close();
		script.remove();
		QFile::remove(sourcePath);
		failApply(u"Не удалось записать сценарий обновления."_q);
		return;
	}
	script.close();

	// ShellExecuteW passes parameters verbatim; the doubled outer quotes let
	// cmd.exe strip exactly one pair and keep the quoted script path intact,
	// which matters when the working directory contains spaces or parentheses.
	const auto parameters = u"/c \"\""_q
		+ QDir::toNativeSeparators(scriptPath)
		+ u"\"\""_q;
	const auto result = ShellExecuteW(
		nullptr,
		nullptr,
		L"cmd.exe",
		parameters.toStdWString().c_str(),
		nullptr,
		SW_HIDE);
	if (reinterpret_cast<INT_PTR>(result) <= 32) {
		QFile::remove(scriptPath);
		QFile::remove(sourcePath);
		failApply(u"Не удалось запустить сценарий обновления."_q);
		return;
	}
	clearDownloadState();
	Core::Quit();
#else
	Q_UNUSED(info);
	QFile::remove(sourcePath);
	failApply(u"Установка обновлений поддерживается только в Windows."_q);
#endif
}

} // namespace

bool CheckForUpdates(Window::SessionController *controller, bool interactive) {
	Q_UNUSED(controller);
	return Instance().check(interactive);
}

void Init() {
	if (!AyuSettings::getInstance().vgxAutoUpdate()) {
		return;
	}
	Instance().startAutoCheck();
}

} // namespace VgxUpdate
