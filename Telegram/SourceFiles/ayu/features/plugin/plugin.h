// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#pragma once

#include "rpl/producer.h"

#include "base/basic_types.h"

#include <QString>
#include <QStringList>

#include <vector>

class HistoryItem;

namespace AyuFeatures::Plugin {

struct Command {
	QString name;
	QString title;
};

struct PluginInfo {
	QString file;
	QString name;
	QString version;
	QString author;
	QString description;
	QStringList permissions;
	QStringList grantedPermissions;
	QString error;
	bool enabled = true;
	bool loaded = false;
	std::vector<Command> commands;
};

struct CatalogEntry {
	QString id;
	QString name;
	QString version;
	QString author;
	QString description;
	QString file;
	QString url;
	bool bundled = false;
	bool installed = false;
};

void Init();
void OnEnabledChanged();
void Restart();

// True while the Python host sidecar process is running.
[[nodiscard]] bool Running();

// Called from hooks (History::newItemAdded / History::addNewMessage)
// with the added item.
void NotifyItem(const HistoryItem *item);
void NotifyMessage(const HistoryItem *item);

[[nodiscard]] QString PluginsPath();
[[nodiscard]] QString StatusPath();
[[nodiscard]] QString HostLogPath();

// Installed plugins as reported by the host (status.json) plus a directory
// scan fallback when the host is not running.
[[nodiscard]] std::vector<PluginInfo> Installed();

// Catalog from the downloaded catalog.json or the bundled one.
[[nodiscard]] std::vector<CatalogEntry> Catalog();

// Downloads the catalog into the state directory. Calls `done` on the main
// thread; on failure the previously saved/bundled catalog stays in use.
void RefreshCatalog(Fn<void(bool ok, const QString &error)> done = {});

// Installs a catalog entry into the plugins directory (bundled copy or
// download). Calls `done` on the main thread.
void InstallPlugin(
	const CatalogEntry &entry,
	Fn<void(bool ok, const QString &error)> done = {});

bool SetPluginEnabled(const QString &file, bool enabled);
bool RemovePlugin(const QString &file);

// Permissions: declared in the plugin manifest, granted by the user in UI
// and stored in <feature-root>/permissions.json (enforced by the Python host).
[[nodiscard]] QStringList NormalizePermissions(const QStringList &permissions);
[[nodiscard]] QStringList GrantedPermissions(const QString &file);
[[nodiscard]] QStringList MissingPermissions(const QStringList &declared,
	const QStringList &granted);
[[nodiscard]] bool SetPermission(
	const QString &file,
	const QString &permission,
	bool granted);
[[nodiscard]] bool GrantAllPermissions(const QString &file);
[[nodiscard]] QString PermissionTitle(const QString &permission);
[[nodiscard]] QString PermissionDescription(const QString &permission);

// Fires a UI command registered by the plugin through vgx.command().
void TriggerCommand(const QString &file, const QString &command);

void OpenPluginsFolder();
void OpenHostLog();

[[nodiscard]] const QString &Status();
[[nodiscard]] rpl::producer<QString> StatusValue();

} // namespace AyuFeatures::Plugin
