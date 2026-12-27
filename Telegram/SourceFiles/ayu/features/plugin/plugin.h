// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#pragma once

#include "rpl/producer.h"

#include "base/basic_types.h"

#include <QString>
#include <QStringList>

#include <utility>
#include <vector>

class History;
class HistoryItem;

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace AyuFeatures::Plugin {

struct Command {
	QString name;
	QString title;
};

struct MenuItem {
	QString id;
	QString scope;
	QString title;
};

struct SettingField {
	QString key;
	QString type;
	QString title;
	QString description;
	QString placeholder;
	QString defaultValue;
	std::vector<std::pair<QString, QString>> options;
};

struct PluginInfo {
	QString file;
	QString id;
	QString name;
	QString version;
	QString author;
	QString description;
	QStringList permissions;
	QStringList grantedPermissions;
	QStringList requirements;
	QString updateUrl;
	QString icon;
	int apiVersion = 1;
	int timers = 0;
	int errors = 0;
	QString lastError;
	QString error;
	bool enabled = true;
	bool loaded = false;
	std::vector<Command> commands;
	std::vector<MenuItem> menus;
	std::vector<SettingField> settings;
	std::vector<std::pair<QString, QString>> settingValues;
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

// Stage 3 events: edits, deletions, reactions, chat focus, notifications.
void NotifyEdited(const HistoryItem *item);
void NotifyDeleted(const HistoryItem *item);
void NotifyReaction(const HistoryItem *item, const QString &emoji);
void NotifyChatOpened(const History *history);
void NotifyChatClosed(const History *history);
void NotifyNotification(const HistoryItem *item);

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

// Adds menu items registered through vgx.menu() to the message context menu.
// 
void AddContextMenuItems(Ui::PopupMenu *menu, const HistoryItem *item);

// Sends a setting value change to the Python host.
void SetPluginSetting(
	const QString &file,
	const QString &key,
	const QString &value);

// Current value of a plugin setting from status.json.
[[nodiscard]] QString SettingValue(
	const PluginInfo &info,
	const QString &key,
	const QString &fallback = QString());

void OpenPluginsFolder();
void OpenHostLog();

// Stage 3: plugin packages (.vgxplugin), updates, console and log viewer.
void InstallPluginFile(const QString &path);
void CheckPluginUpdates(const QString &file = QString());
void OpenPluginConsole(const QString &file);
void ShowPluginLog(const QString &file = QString());

[[nodiscard]] const QString &Status();
[[nodiscard]] rpl::producer<QString> StatusValue();

} // namespace AyuFeatures::Plugin
