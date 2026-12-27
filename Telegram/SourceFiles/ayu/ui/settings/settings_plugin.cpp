// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/ui/settings/settings_plugin.h"

#include "ayu/ayu_settings.h"
#include "ayu/features/plugin/plugin.h"
#include "ayu/ui/boxes/edit_mark_box.h"
#include "ayu/ui/settings/ayu_builder.h"
#include "ayu/ui/settings/settings_main.h"
#include "base/weak_ptr.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QMimeData>
#include <QUrl>

#include <memory>

namespace Settings {

using namespace Builder;
using namespace AyuBuilder;

namespace Plugin = AyuFeatures::Plugin;

namespace {

QString PluginStatusText(const Plugin::PluginInfo &info) {
	if (!info.enabled) {
		return QString("выключен");
	} else if (!Plugin::MissingPermissions(
			info.permissions,
			info.grantedPermissions).isEmpty()) {
		return QString("требует разрешения");
	} else if (!info.error.isEmpty()) {
		return QString("ошибка");
	} else if (info.errors > 0) {
		return QString("работает (ошибок: %1)").arg(info.errors);
	}
	return info.loaded ? QString("работает") : QString("ожидает");
}

QString PluginTitle(const Plugin::PluginInfo &info) {
	return info.version.isEmpty()
		? info.name
		: info.name + QString(" v") + info.version;
}

void BuildPlugins(SectionBuilder &builder, AyuSectionBuilder &ayu) {
	auto *settings = &AyuSettings::getInstance();
	const auto controller = builder.controller();

	builder.addSubsectionTitle(rpl::single(QString(
		"Плагины на Python (через встроенный рантайм)")));

	ayu.addSettingToggle({
		.id = u"vgx/pluginApiEnabled"_q,
		.title = rpl::single(QString("Плагинный API")),
		.getter = &AyuSettings::pluginApiEnabled,
		.setter = &AyuSettings::setPluginApiEnabled,
	});

	builder.addDividerText(Plugin::StatusValue());

	builder.addButton({
		.id = u"vgx/pluginRestart"_q,
		.title = rpl::single(QString("Перезапустить плагины")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			Plugin::Restart();
			controller->showToast(
				settings->pluginApiEnabled()
					? QString("Плагины перезапускаются…")
					: QString("Сначала включите плагинный API"));
		},
	});

	builder.addButton({
		.id = u"vgx/pluginOpenFolder"_q,
		.title = rpl::single(QString("Открыть папку плагинов")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [] {
			Plugin::OpenPluginsFolder();
		},
	});

	builder.addButton({
		.id = u"vgx/pluginOpenLog"_q,
		.title = rpl::single(QString("Открыть лог плагинов")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [] {
			Plugin::OpenHostLog();
		},
	});

	builder.addButton({
		.id = u"vgx/pluginShowLog"_q,
		.title = rpl::single(QString("Показать лог в окне")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [] {
			Plugin::ShowPluginLog(QString());
		},
	});

	builder.addButton({
		.id = u"vgx/pluginInstallPackage"_q,
		.title = rpl::single(QString("Установить .vgxplugin…")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			const auto path = QFileDialog::getOpenFileName(
				nullptr,
				QString("Выберите пакет плагина"),
				QString(),
				QString("Пакеты плагинов (*.vgxplugin);;Все файлы (*.*)"));
			if (!path.isEmpty()) {
				Plugin::InstallPluginFile(path);
				controller->showToast(
					QString("Установка пакета: ")
						+ QFileInfo(path).fileName());
			}
		},
	});

	builder.addDividerText(rpl::single(QString(
		"Плагин — это .py-файл или пакет .vgxplugin (zip с manifest.json, "
		"plugin.py и ресурсами). Он может декларировать PLUGIN = {name, "
		"version, author, description, permissions, requires, "
		"api_version, update_url, settings}, подписываться на события "
		"через vgx.on(): message, item, settings, edit, delete, reaction, "
		"chat_open, chat_close, notification, typed_command, startup, "
		"shutdown, timer и собственные события vgx.emit(); отвечать "
		"через vgx.reply/vgx.send, отправлять файлы vgx.send_file, "
		"редактировать vgx.edit, удалять vgx.delete, пересылать "
		"vgx.forward, ставить реакции vgx.react, отмечать прочитанным "
		"vgx.mark_read; хранить данные в storage; добавлять кнопки "
		"vgx.command(), пункты меню vgx.menu(), диалоги vgx.dialog(), "
		"тосты vgx.toast(), таймеры vgx.every/vgx.after/vgx.daily и "
		"свои настройки полем settings. Пакеты .vgxplugin можно "
		"перетащить в это окно настроек. Плагины с update_url "
		"обновляются автоматически (sha256 проверяется).")));
}

void BuildInstalled(SectionBuilder &builder, AyuSectionBuilder &ayu) {
	const auto controller = builder.controller();
	const auto showOther = builder.showOther();
	const auto list = Plugin::Installed();

	builder.addSubsectionTitle(rpl::single(QString("Установленные плагины")));

	if (list.empty()) {
		builder.addDividerText(rpl::single(QString(
			"Плагинов пока нет. Положите .py-файл в папку плагинов.")));
	}

	for (const auto &info : list) {
		const auto file = info.file;
		const auto title = PluginTitle(info);
		const auto button = builder.addButton({
			.id = u"vgx/plugin/"_q + file,
			.title = rpl::single(title),
			.st = &st::settingsButtonNoIcon,
			.label = rpl::single(PluginStatusText(info)),
			.toggled = rpl::single(info.enabled),
		});
		if (button) {
			const auto current = std::make_shared<bool>(info.enabled);
			button->toggledValue(
			) | rpl::filter([=](bool enabled) {
				return enabled != *current;
			}) | on_next([=](bool enabled) {
				*current = enabled;
				Plugin::SetPluginEnabled(file, enabled);
				controller->showToast(enabled
					? QString("Плагин включён")
					: QString("Плагин выключен"));
			}, button->lifetime());
		}

		auto details = QStringList();
		if (!info.description.isEmpty()) {
			details.push_back(info.description);
		}
		if (!info.error.isEmpty()) {
			details.push_back(QString("Ошибка: ") + info.error);
		}
		if (!info.id.isEmpty() && info.id != info.file.chopped(3)) {
			details.push_back(QString("ID: ") + info.id);
		}
		if (info.apiVersion > 1) {
			details.push_back(
				QString("API плагина: v%1").arg(info.apiVersion));
		}
		if (!info.requirements.isEmpty()) {
			details.push_back(QString("Зависимости: ")
				+ info.requirements.join(", "));
		}
		if (info.timers > 0) {
			details.push_back(
				QString("Активных таймеров: %1").arg(info.timers));
		}
		if (info.errors > 0) {
			details.push_back(
				QString("Ошибок при работе: %1").arg(info.errors));
		}
		if (!info.lastError.isEmpty()) {
			details.push_back(QString("Последняя ошибка: ")
				+ info.lastError);
		}
		const auto missing = Plugin::MissingPermissions(
			info.permissions,
			info.grantedPermissions);
		if (!missing.isEmpty()) {
			details.push_back(QString(
				"Не хватает разрешений: ") + missing.join(", "));
		}
		details.push_back(QString("Файл: ") + file);
		if (!info.updateUrl.isEmpty()) {
			details.push_back(QString("Обновления: ")
				+ info.updateUrl);
		}
		builder.addDividerText(rpl::single(details.join('\n')));

		builder.addButton({
			.id = u"vgx/pluginconsole/"_q + file,
			.title = rpl::single(QString("Консоль Python (REPL)")),
			.st = &st::settingsButtonNoIcon,
			.onClick = [=] {
				Plugin::OpenPluginConsole(file);
			},
		});
		builder.addButton({
			.id = u"vgx/pluginlog/"_q + file,
			.title = rpl::single(QString("Лог плагина")),
			.st = &st::settingsButtonNoIcon,
			.onClick = [=] {
				Plugin::ShowPluginLog(file);
			},
		});
		builder.addButton({
			.id = u"vgx/pluginupdate/"_q + file,
			.title = rpl::single(QString("Проверить обновление")),
			.st = &st::settingsButtonNoIcon,
			.onClick = [=] {
				if (info.updateUrl.isEmpty()) {
					controller->showToast(
						QString("У плагина не указан update_url"));
					return;
				}
				Plugin::CheckPluginUpdates(file);
				controller->showToast(
					QString("Проверка обновлений: ") + info.name);
			},
		});

		if (!info.permissions.isEmpty()) {
			builder.addSubsectionTitle(rpl::single(
				QString("Разрешения плагина")));
			for (const auto &perm : info.permissions) {
				const auto granted = info.grantedPermissions.contains(perm);
				const auto permButton = builder.addButton({
					.id = u"vgx/pluginperm/"_q + file + u"/"_q + perm,
					.title = rpl::single(
						Plugin::PermissionTitle(perm)),
					.st = &st::settingsButtonNoIcon,
					.label = rpl::single(QString(
						Plugin::PermissionDescription(perm)
						+ (granted
							? QString(" — разрешено")
							: QString(" — запрещено")))),
					.toggled = rpl::single(granted),
				});
				if (permButton) {
					const auto current = std::make_shared<bool>(granted);
					permButton->toggledValue(
					) | rpl::filter([=](bool value) {
						return value != *current;
					}) | on_next([=](bool value) {
						*current = value;
						(void)Plugin::SetPermission(file, perm, value);
						if (showOther) {
							showOther(VgxPlugin::Id());
						}
					}, permButton->lifetime());
				}
			}
			if (!missing.isEmpty()) {
				builder.addButton({
					.id = u"vgx/pluginallow/"_q + file,
					.title = rpl::single(
						QString("Разрешить все")),
					.st = &st::settingsButtonNoIcon,
					.onClick = [=] {
						(void)Plugin::GrantAllPermissions(file);
						if (showOther) {
							showOther(VgxPlugin::Id());
						}
					},
				});
			}
		}

		if (!info.settings.empty()) {
			builder.addSubsectionTitle(rpl::single(
				QString("Настройки плагина")));
			for (const auto &field : info.settings) {
				const auto key = field.key;
				const auto current = Plugin::SettingValue(
					info,
					key,
					field.defaultValue);
				if (field.type == u"toggle"_q) {
					const auto enabledValue = (current == u"true"_q
						|| current == u"1"_q);
					const auto toggle = builder.addButton({
						.id = u"vgx/pluginsetting/"_q + file + u"/"_q + key,
						.title = rpl::single(field.title),
						.st = &st::settingsButtonNoIcon,
						.label = rpl::single(field.description),
						.toggled = rpl::single(enabledValue),
					});
					if (toggle) {
						const auto state
							= std::make_shared<bool>(enabledValue);
						toggle->toggledValue(
						) | rpl::filter([=](bool value) {
							return value != *state;
						}) | on_next([=](bool value) {
							*state = value;
							Plugin::SetPluginSetting(
								file,
								key,
								value
									? u"true"_q
									: u"false"_q);
						}, toggle->lifetime());
					}
				} else if (field.type == u"select"_q
					&& !field.options.empty()) {
					auto titles = std::vector<QString>();
					auto values = std::vector<QString>();
					auto initial = 0;
					for (auto i = 0; i != int(field.options.size()); ++i) {
						titles.push_back(field.options[i].second);
						values.push_back(field.options[i].first);
						if (field.options[i].first == current) {
							initial = i;
						}
					}
					ayu.addChooseButton({
						.id = u"vgx/pluginsetting/"_q
							+ file
							+ u"/"_q
							+ key,
						.title = rpl::single(field.title),
						.boxTitle = rpl::single(field.title),
						.initialSelection = initial,
						.options = titles,
						.setter = [=](int index) {
							if (index >= 0
								&& index < int(values.size())) {
								Plugin::SetPluginSetting(
									file,
									key,
									values[index]);
							}
						},
					});
					if (!field.description.isEmpty()) {
						builder.addDividerText(
							rpl::single(field.description));
					}
				} else {
					builder.addButton({
						.id = u"vgx/pluginsetting/"_q
							+ file
							+ u"/"_q
							+ key,
						.title = rpl::single(field.title),
						.st = &st::settingsButtonNoIcon,
						.label = rpl::single(current.isEmpty()
							? field.description
							: current),
						.onClick = [=] {
							auto box = Box<EditMarkBox>(
								rpl::single(field.title),
								current,
								field.defaultValue,
								[=](const QString &value) {
									Plugin::SetPluginSetting(
										file,
										key,
										value);
									if (showOther) {
										showOther(VgxPlugin::Id());
									}
								});
							Ui::show(std::move(box));
						},
					});
				}
			}
		}

		for (const auto &command : info.commands) {
			const auto name = command.name;
			const auto commandTitle = command.title;
			builder.addButton({
				.id = u"vgx/plugincmd/"_q + file + u"/"_q + name,
				.title = rpl::single(
					QString("▶ ") + commandTitle),
				.st = &st::settingsButtonNoIcon,
				.onClick = [=] {
					Plugin::TriggerCommand(file, name);
					controller->showToast(
						QString("Команда отправлена: ") + commandTitle);
				},
			});
		}
	}

	builder.addButton({
		.id = u"vgx/pluginRefresh"_q,
		.title = rpl::single(QString("Обновить список")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			if (showOther) {
				showOther(VgxPlugin::Id());
			}
		},
	});
}

const auto kMeta = BuildHelper({
	.id = VgxPlugin::Id(),
	.parentId = AyuMain::Id(),
	.title = QString("Плагины"),
	.icon = &st::menuIconNetwork,
}, [](SectionBuilder &builder) {
	auto ayu = AyuSectionBuilder(builder);

	builder.addSkip();
	BuildPlugins(builder, ayu);
	builder.addSkip();
	BuildInstalled(builder, ayu);
	builder.addSkip();
});

} // namespace

rpl::producer<QString> VgxPlugin::title() {
	return rpl::single(QString("Плагины"));
}

VgxPlugin::VgxPlugin(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

void VgxPlugin::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kMeta.build);
	Ui::ResizeFitChild(this, content);
	setAcceptDrops(true);
}

void VgxPlugin::dragEnterEvent(QDragEnterEvent *e) {
	const auto mime = e->mimeData();
	if (!mime || !mime->hasUrls()) {
		e->ignore();
		return;
	}
	for (const auto &url : mime->urls()) {
		if (url.isLocalFile()
			&& url.toLocalFile().endsWith(
				QStringLiteral(".vgxplugin"),
				Qt::CaseInsensitive)) {
			e->acceptProposedAction();
			return;
		}
	}
	e->ignore();
}

void VgxPlugin::dropEvent(QDropEvent *e) {
	const auto mime = e->mimeData();
	if (!mime || !mime->hasUrls()) {
		e->ignore();
		return;
	}
	auto installed = 0;
	for (const auto &url : mime->urls()) {
		if (!url.isLocalFile()) {
			continue;
		}
		const auto path = url.toLocalFile();
		if (!path.endsWith(
				QStringLiteral(".vgxplugin"),
				Qt::CaseInsensitive)) {
			continue;
		}
		Plugin::InstallPluginFile(path);
		++installed;
	}
	if (installed > 0) {
		controller()->showToast(QString("Установка пакетов: %1")
			.arg(installed));
		e->acceptProposedAction();
	} else {
		e->ignore();
	}
}

Type VgxPluginId() {
	return VgxPlugin::Id();
}

} // namespace Settings
