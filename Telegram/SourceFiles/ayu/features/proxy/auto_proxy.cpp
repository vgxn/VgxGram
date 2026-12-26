// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/features/proxy/auto_proxy.h"

#include "ayu/ayu_settings.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/core_settings_proxy.h"
#include "mtproto/mtproto_proxy_data.h"
#include "settings.h"
#include "storage/localstorage.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QRandomGenerator>
#include <QtCore/QTimer>
#include <QtNetwork/QTcpSocket>

#include <crl/crl.h>
#include <zlib.h>

#include <algorithm>
#include <vector>

#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#endif

namespace AyuFeatures::AutoProxy {
namespace {

constexpr int kRuntimeResourceId = 22096;
constexpr auto kRuntimeFolder = "proxy_runtime";
constexpr auto kMarkerFile = ".vgx_runtime_version";
constexpr int kDefaultPort = 1443;
constexpr int kReadyTimeoutMs = 20000;
constexpr int kProbeIntervalMs = 250;
constexpr qsizetype kMaxFileSize = 256 * 1024 * 1024;
constexpr quint64 kMaxTotalSize = 512ULL * 1024 * 1024;

struct ZipEntry {
	QString name;
	quint16 method = 0;
	quint32 crc = 0;
	quint64 csize = 0;
	quint64 usize = 0;
	quint64 offset = 0;
};

struct ExtractResult {
	bool ok = false;
	QString error;
};

[[nodiscard]] quint16 Read16(const uchar *p) {
	return quint16(p[0]) | (quint16(p[1]) << 8);
}

[[nodiscard]] quint32 Read32(const uchar *p) {
	return quint32(p[0])
		| (quint32(p[1]) << 8)
		| (quint32(p[2]) << 16)
		| (quint32(p[3]) << 24);
}

[[nodiscard]] QString RuntimeVersion(const uchar *data, qsizetype size) {
	quint64 hash = 1469598103934665603ULL;
	for (qsizetype i = 0; i < size; ++i) {
		hash ^= data[i];
		hash *= 1099511628211ULL;
	}
	return QString::number(size) + '-' + QString::number(hash, 16);
}

// Resource view stays valid for the whole process lifetime, so the
// extraction can safely run on a worker thread without copying 15 MB.
struct ResourceView {
	const uchar *data = nullptr;
	qsizetype size = 0;
};

[[nodiscard]] ResourceView RuntimeResource() {
#ifdef Q_OS_WIN
	const auto res = FindResourceW(
		nullptr,
		MAKEINTRESOURCEW(kRuntimeResourceId),
		RT_RCDATA);
	if (!res) {
		return {};
	}
	const auto size = SizeofResource(nullptr, res);
	const auto loaded = LoadResource(nullptr, res);
	if (!loaded || !size) {
		return {};
	}
	const auto data = static_cast<const uchar*>(LockResource(loaded));
	if (!data) {
		return {};
	}
	return { data, qsizetype(size) };
#else
	return {};
#endif
}

[[nodiscard]] bool ParseCentralDirectory(
		const uchar *data,
		qsizetype size,
		std::vector<ZipEntry> &entries,
		QString &error) {
	if (size < 22) {
		error = QStringLiteral("zip too small");
		return false;
	}
	const auto lowest = std::max<qsizetype>(0, size - 65557);
	qsizetype eocd = -1;
	for (auto i = size - 22; i >= lowest; --i) {
		if (Read32(data + i) == 0x06054b50) {
			eocd = i;
			break;
		}
	}
	if (eocd < 0) {
		error = QStringLiteral("zip end of central directory not found");
		return false;
	}
	const auto disk = Read16(data + eocd + 4);
	const auto cdDisk = Read16(data + eocd + 6);
	const auto countDisk = Read16(data + eocd + 8);
	const auto count = Read16(data + eocd + 10);
	const auto cdSize = Read32(data + eocd + 12);
	const auto cdOffset = Read32(data + eocd + 16);
	if (disk != 0 || cdDisk != 0 || countDisk != count) {
		error = QStringLiteral("multi-disk zip unsupported");
		return false;
	}
	if (quint64(cdOffset) + quint64(cdSize) > quint64(size)) {
		error = QStringLiteral("bad central directory bounds");
		return false;
	}
	auto pos = qsizetype(cdOffset);
	for (int i = 0; i != count; ++i) {
		if (pos + 46 > size || Read32(data + pos) != 0x02014b50) {
			error = QStringLiteral("bad central directory header");
			return false;
		}
		const auto nameLen = Read16(data + pos + 28);
		const auto extraLen = Read16(data + pos + 30);
		const auto commentLen = Read16(data + pos + 32);
		if (pos + 46 + nameLen + extraLen + commentLen > size) {
			error = QStringLiteral("truncated central directory header");
			return false;
		}
		auto entry = ZipEntry();
		entry.method = Read16(data + pos + 10);
		entry.crc = Read32(data + pos + 16);
		entry.csize = Read32(data + pos + 20);
		entry.usize = Read32(data + pos + 24);
		entry.offset = Read32(data + pos + 42);
		entry.name = QString::fromUtf8(
			reinterpret_cast<const char*>(data + pos + 46),
			nameLen);
		entries.push_back(std::move(entry));
		pos += 46 + nameLen + extraLen + commentLen;
	}
	return true;
}

[[nodiscard]] bool SafeRelativePath(const QString &raw, QString &out) {
	auto name = raw;
	name.replace('\\', '/');
	if (name.startsWith('/') || name.contains(':')) {
		return false;
	}
	const auto parts = name.split('/', Qt::SkipEmptyParts);
	if (parts.isEmpty()) {
		return false;
	}
	for (const auto &part : parts) {
		if (part == QStringLiteral(".") || part == QStringLiteral("..")) {
			return false;
		}
	}
	out = parts.join('/');
	return true;
}

[[nodiscard]] ExtractResult ExtractRuntime(
		const uchar *data,
		qsizetype size,
		const QString &target,
		const QString &version) {
	auto result = ExtractResult();
	std::vector<ZipEntry> entries;
	if (!ParseCentralDirectory(data, size, entries, result.error)) {
		return result;
	}
	if (!QDir().mkpath(target)) {
		result.error = QStringLiteral("cannot create ") + target;
		return result;
	}
	quint64 total = 0;
	auto output = QByteArray();
	const auto targetPrefix = target + QLatin1Char('/');
	for (const auto &entry : entries) {
		if (entry.name.endsWith(QLatin1Char('/'))) {
			continue;
		}
		auto name = QString();
		if (!SafeRelativePath(entry.name, name)) {
			result.error = QStringLiteral("unsafe zip entry: ") + entry.name;
			return result;
		}
		if (entry.usize > quint64(kMaxFileSize)) {
			result.error = QStringLiteral("zip entry too large: ") + name;
			return result;
		}
		total += entry.usize;
		if (total > kMaxTotalSize) {
			result.error = QStringLiteral("zip expands past the size cap");
			return result;
		}
		if (entry.offset + 30 > quint64(size)
			|| Read32(data + entry.offset) != 0x04034b50) {
			result.error = QStringLiteral("bad local header: ") + name;
			return result;
		}
		const auto localNameLen = Read16(data + entry.offset + 26);
		const auto localExtraLen = Read16(data + entry.offset + 28);
		const auto dataStart = entry.offset + 30 + localNameLen + localExtraLen;
		if (dataStart + entry.csize > quint64(size)) {
			result.error = QStringLiteral("truncated entry data: ") + name;
			return result;
		}
		const auto *src = data + dataStart;
		if (entry.method == 0) {
			if (entry.csize != entry.usize) {
				result.error = QStringLiteral("stored size mismatch: ") + name;
				return result;
			}
			output = QByteArray(
				reinterpret_cast<const char*>(src),
				qsizetype(entry.usize));
		} else if (entry.method == 8) {
			output.resize(qsizetype(entry.usize));
			z_stream zs{};
			if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
				result.error = QStringLiteral("inflateInit2 failed");
				return result;
			}
			zs.next_in = const_cast<Bytef*>(src);
			zs.avail_in = uInt(entry.csize);
			zs.next_out = reinterpret_cast<Bytef*>(output.data());
			zs.avail_out = uInt(entry.usize);
			const auto rc = inflate(&zs, Z_FINISH);
			const auto written = zs.total_out;
			inflateEnd(&zs);
			if (rc != Z_STREAM_END || written != entry.usize) {
				result.error = QStringLiteral("inflate failed: ") + name;
				return result;
			}
		} else {
			result.error = QStringLiteral("unsupported zip method: ")
				+ QString::number(entry.method);
			return result;
		}
		const auto crc = crc32(
			0,
			reinterpret_cast<const Bytef*>(output.constData()),
			uInt(output.size()));
		if (quint32(crc) != entry.crc) {
			result.error = QStringLiteral("crc mismatch: ") + name;
			return result;
		}
		const auto fullPath = targetPrefix + name;
		const auto slash = fullPath.lastIndexOf(QLatin1Char('/'));
		if (slash > 0 && !QDir().mkpath(fullPath.left(slash))) {
			result.error = QStringLiteral("cannot create folder for ") + name;
			return result;
		}
		auto file = QFile(fullPath);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			result.error = QStringLiteral("cannot write ") + name;
			return result;
		}
		if (file.write(output) != output.size()) {
			result.error = QStringLiteral("short write: ") + name;
			return result;
		}
		file.close();
	}
	auto marker = QFile(targetPrefix + QLatin1String(kMarkerFile));
	if (!marker.open(QIODevice::WriteOnly | QIODevice::Truncate)
		|| marker.write(version.toUtf8()) != version.toUtf8().size()) {
		result.error = QStringLiteral("cannot write runtime marker");
		return result;
	}
	marker.close();
	result.ok = true;
	return result;
}

[[nodiscard]] bool RuntimeReady(
		const QString &root,
		const QString &version) {
	const auto python = root + QStringLiteral("/python/python.exe");
	const auto module = root + QStringLiteral("/proxy/tg_ws_proxy.py");
	if (!QFileInfo::exists(python) || !QFileInfo::exists(module)) {
		return false;
	}
	auto marker = QFile(root + QLatin1Char('/') + QLatin1String(kMarkerFile));
	if (!marker.open(QIODevice::ReadOnly)) {
		return false;
	}
	return QString::fromUtf8(marker.readAll()) == version;
}

[[nodiscard]] QString GenerateSecret() {
	auto result = QString();
	result.reserve(32);
	const auto alphabet = "0123456789abcdef";
	auto rng = QRandomGenerator::system();
	while (result.size() < 32) {
		const auto value = rng->generate();
		for (auto shift = 0; shift != 32 && result.size() < 32; shift += 4) {
			result.append(QLatin1Char(alphabet[(value >> shift) & 0xF]));
		}
	}
	return result;
}

[[nodiscard]] QString RuntimeRoot() {
	return cWorkingDir() + QLatin1String(kRuntimeFolder);
}

struct State {
	QProcess *process = nullptr;
	QTimer *poll = nullptr;
	QTimer *timeout = nullptr;
	QTcpSocket *probe = nullptr;
	HANDLE job = nullptr;
	QElapsedTimer clock;
	int generation = 0;
	int port = kDefaultPort;
	QString secret;
	bool ownsProxy = false;
	rpl::variable<QString> status = QStringLiteral("Прокси выключен");
};

[[nodiscard]] State &S() {
	static auto *state = new State();
	return *state;
}

void SetStatus(const QString &value) {
	S().status = value;
}

void CleanupProbe() {
	auto &s = S();
	if (s.probe) {
		s.probe->disconnect();
		s.probe->abort();
		s.probe->deleteLater();
		s.probe = nullptr;
	}
}

void StopTimers() {
	auto &s = S();
	if (s.poll) {
		s.poll->stop();
		s.poll->deleteLater();
		s.poll = nullptr;
	}
	if (s.timeout) {
		s.timeout->stop();
		s.timeout->deleteLater();
		s.timeout = nullptr;
	}
	CleanupProbe();
}

void CloseJob() {
#ifdef Q_OS_WIN
	auto &s = S();
	if (s.job) {
		// KILL_ON_JOB_CLOSE: closing the job terminates any process inside it.
		CloseHandle(s.job);
		s.job = nullptr;
	}
#endif
}

#ifdef Q_OS_WIN
void AssignToJob(QProcess *process) {
	auto &s = S();
	CloseJob();
	const auto job = CreateJobObjectW(nullptr, nullptr);
	if (!job) {
		return;
	}
	auto info = JOBOBJECT_EXTENDED_LIMIT_INFORMATION{};
	info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	SetInformationJobObject(
		job,
		JobObjectExtendedLimitInformation,
		&info,
		sizeof(info));
	const auto handle = OpenProcess(
		PROCESS_SET_QUOTA | PROCESS_TERMINATE,
		FALSE,
		DWORD(process->processId()));
	if (handle && AssignProcessToJobObject(job, handle)) {
		// The job handle lives in State until the runtime is stopped;
		// an abrupt VgxGram exit closes it and takes python down too.
		s.job = job;
	} else {
		CloseHandle(job);
	}
	if (handle) {
		CloseHandle(handle);
	}
}
#endif

void KillProcess() {
	auto &s = S();
	if (!s.process) {
		CloseJob();
		return;
	}
	const auto process = s.process;
	s.process = nullptr;
	process->disconnect();
	if (process->state() != QProcess::NotRunning) {
		process->kill();
		if (!process->waitForFinished(3000)) {
			process->kill();
			process->waitForFinished(1500);
		}
	}
	CloseJob();
	process->deleteLater();
}

[[nodiscard]] bool IsOurProxy(
		const MTP::ProxyData &proxy,
		int port,
		const QString &secret) {
	return proxy.type == MTP::ProxyData::Type::Mtproto
		&& proxy.host == QStringLiteral("127.0.0.1")
		&& proxy.port == uint32(port)
		&& proxy.password == (QStringLiteral("dd") + secret);
}

[[nodiscard]] bool CurrentProxyIsOurs() {
	const auto &proxy = Core::App().settings().proxy();
	if (!proxy.isEnabled()) {
		return false;
	}
	const auto &s = S();
	return IsOurProxy(proxy.selected(), s.port, s.secret);
}

void RestoreSystemProxy() {
	auto &s = S();
	if (!s.ownsProxy) {
		return;
	}
	s.ownsProxy = false;
	if (CurrentProxyIsOurs()) {
		Core::App().setCurrentProxy(
			MTP::ProxyData(),
			MTP::ProxyData::Settings::System);
		Local::writeSettings();
	}
}

void ApplyProxy() {
	auto &s = S();
	auto data = MTP::ProxyData();
	data.type = MTP::ProxyData::Type::Mtproto;
	data.host = QStringLiteral("127.0.0.1");
	data.port = uint32(s.port);
	data.password = QStringLiteral("dd") + s.secret;
	if (!data.valid()) {
		SetStatus(QStringLiteral("Ошибка: недопустимый секрет прокси"));
		return;
	}
	Core::App().setCurrentProxy(data, MTP::ProxyData::Settings::Enabled);
	Local::writeSettings();
	s.ownsProxy = true;
	SetStatus(
		QStringLiteral("Прокси работает: 127.0.0.1:%1").arg(s.port));
}

void Fail(const QString &error) {
	auto &s = S();
	StopTimers();
	KillProcess();
	s.ownsProxy = false;
	SetStatus(QStringLiteral("Ошибка: ") + error);
	LOG(("AutoProxy error: %1").arg(error));
}

[[nodiscard]] QString ReadStderrTail(const QString &root) {
	auto file = QFile(root + QStringLiteral("/proxy_stderr.log"));
	if (!file.open(QIODevice::ReadOnly)) {
		return QString();
	}
	const auto data = file.read(4096).trimmed();
	return QString::fromUtf8(data);
}

void Launch(int generation) {
	auto &s = S();
	if (generation != s.generation) {
		return;
	}
	const auto root = RuntimeRoot();
	const auto python = root + QStringLiteral("/python/python.exe");
	if (!QFileInfo::exists(python)) {
		Fail(QStringLiteral("не найден встроенный Python"));
		return;
	}
	StopTimers();
	KillProcess();

	auto process = new QProcess();
	s.process = process;
	QObject::connect(
		process,
		QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
		[generation, process](int code, QProcess::ExitStatus status) {
			auto &state = S();
			if (state.process != process || generation != state.generation) {
				return;
			}
			state.process = nullptr;
			StopTimers();
			state.ownsProxy = false;
			const auto tail = ReadStderrTail(RuntimeRoot());
			auto message = QStringLiteral("процесс прокси завершился (код %1)")
				.arg(code);
			if (!tail.isEmpty()) {
				message += QStringLiteral(": ") + tail;
			}
			Q_UNUSED(status);
			SetStatus(QStringLiteral("Ошибка: ") + message);
			LOG(("AutoProxy exit: %1").arg(message));
			process->deleteLater();
		});

	auto env = QProcessEnvironment::systemEnvironment();
	env.insert(QStringLiteral("PYTHONDONTWRITEBYTECODE"), QStringLiteral("1"));
	env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
	env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
	process->setProcessEnvironment(env);
	process->setWorkingDirectory(root);
	process->setProgram(python);
	process->setArguments({
		QStringLiteral("-m"),
		QStringLiteral("proxy.tg_ws_proxy"),
		QStringLiteral("--port"),
		QString::number(s.port),
		QStringLiteral("--host"),
		QStringLiteral("127.0.0.1"),
		QStringLiteral("--secret"),
		s.secret,
		QStringLiteral("--log-file"),
		root + QStringLiteral("/proxy.log"),
		QStringLiteral("--log-max-mb"),
		QStringLiteral("2"),
		QStringLiteral("--log-backups"),
		QStringLiteral("1"),
	});
	process->setStandardOutputFile(QProcess::nullDevice());
	process->setStandardErrorFile(
		root + QStringLiteral("/proxy_stderr.log"),
		QIODevice::Truncate);
#ifdef Q_OS_WIN
	process->setCreateProcessArgumentsModifier(
		[](QProcess::CreateProcessArguments *args) {
			args->flags |= CREATE_NO_WINDOW;
		});
#endif
	SetStatus(QStringLiteral("Запуск прокси…"));
	process->start();
	if (!process->waitForStarted(8000)) {
		const auto error = process->errorString();
		process->deleteLater();
		s.process = nullptr;
		Fail(QStringLiteral("не удалось запустить процесс: ") + error);
		return;
	}
#ifdef Q_OS_WIN
	AssignToJob(process);
#endif

	auto probe = new QTcpSocket();
	s.probe = probe;
	QObject::connect(probe, &QTcpSocket::connected, [generation] {
		auto &state = S();
		if (generation != state.generation) {
			return;
		}
		StopTimers();
		ApplyProxy();
	});

	auto poll = new QTimer();
	s.poll = poll;
	QObject::connect(poll, &QTimer::timeout, [generation] {
		auto &state = S();
		if (generation != state.generation) {
			return;
		}
		if (!state.process || state.process->state() == QProcess::NotRunning) {
			return;
		}
		const auto socket = state.probe;
		if (!socket) {
			return;
		}
		if (socket->state() == QAbstractSocket::UnconnectedState) {
			socket->connectToHost(
				QStringLiteral("127.0.0.1"),
				quint16(state.port));
		}
	});
	poll->start(kProbeIntervalMs);

	auto timeout = new QTimer();
	s.timeout = timeout;
	QObject::connect(timeout, &QTimer::timeout, [generation] {
		auto &state = S();
		if (generation != state.generation) {
			return;
		}
		Fail(QStringLiteral("прокси не открыл порт %1 за %2 с")
			.arg(state.port)
			.arg(kReadyTimeoutMs / 1000));
	});
	timeout->start(kReadyTimeoutMs);
}

void OnExtracted(int generation, const ExtractResult &result) {
	auto &s = S();
	if (generation != s.generation) {
		return;
	}
	if (!result.ok) {
		Fail(QStringLiteral("распаковка: ") + result.error);
		return;
	}
	if (AyuSettings::getInstance().autoProxyEnabled()) {
		Launch(generation);
	} else {
		SetStatus(QStringLiteral("Встроенный рантайм готов"));
	}
}

void ContinueStartup() {
	auto &s = S();
	const auto settings = &AyuSettings::getInstance();
	s.port = settings->autoProxyPort();
	s.secret = settings->autoProxySecret();
	if (s.secret.isEmpty()) {
		s.secret = GenerateSecret();
		settings->setAutoProxySecret(s.secret);
	}
	const auto view = RuntimeResource();
	if (!view.data || view.size <= 0) {
		Fail(QStringLiteral("встроенный runtime не найден в ресурсах"));
		return;
	}
	const auto version = RuntimeVersion(view.data, view.size);
	const auto root = RuntimeRoot();
	if (RuntimeReady(root, version)) {
		if (AyuSettings::getInstance().autoProxyEnabled()) {
			Launch(s.generation);
		}
		return;
	}
	SetStatus(QStringLiteral("Распаковка встроенного прокси…"));
	const auto generation = s.generation;
	crl::async([=] {
		const auto result = ExtractRuntime(
			view.data,
			view.size,
			root,
			version);
		crl::on_main([=] {
			OnExtracted(generation, result);
		});
	});
}

} // namespace

void Init() {
	if (const auto app = QCoreApplication::instance()) {
		QObject::connect(app, &QCoreApplication::aboutToQuit, [] {
			Shutdown();
		});
	}
	QTimer::singleShot(1500, [] {
		Start();
	});
}

void Start() {
	auto &s = S();
	if (!AyuSettings::getInstance().autoProxyEnabled()
		&& !AyuSettings::getInstance().pluginApiEnabled()) {
		return;
	}
	if (s.process || s.poll) {
		return;
	}
	++s.generation;
	ContinueStartup();
}

void Stop() {
	auto &s = S();
	++s.generation;
	StopTimers();
	KillProcess();
	RestoreSystemProxy();
	SetStatus(QStringLiteral("Прокси выключен"));
}

void OnEnabledChanged() {
	if (AyuSettings::getInstance().autoProxyEnabled()) {
		Start();
	} else {
		Stop();
	}
}

void Restart() {
	Stop();
	if (AyuSettings::getInstance().autoProxyEnabled()) {
		Start();
	}
}

void Shutdown() {
	auto &s = S();
	++s.generation;
	StopTimers();
	KillProcess();
	CloseJob();
	s.ownsProxy = false;
}

rpl::producer<QString> StatusValue() {
	return S().status.value();
}

QString StatusText() {
	return S().status.current();
}

bool Running() {
	auto &s = S();
	return s.process && s.process->state() == QProcess::Running;
}

QString Link() {
	const auto settings = &AyuSettings::getInstance();
	const auto secret = settings->autoProxySecret();
	if (secret.size() != 32) {
		return QString();
	}
	return QStringLiteral("tg://proxy?server=127.0.0.1&port=%1&secret=dd%2")
		.arg(settings->autoProxyPort())
		.arg(secret);
}

} // namespace AyuFeatures::AutoProxy
