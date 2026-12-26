// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/ui/settings/settings_plugin.h"

#include "ayu/ayu_settings.h"
#include "ayu/features/plugin/plugin.h"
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

#include <memory>

namespace Settings {

using namespace Builder;
using namespace AyuBuilder;

namespace Plugin = AyuFeatures::Plugin;

namespace {

QString PluginStatusText(const Plugin::PluginInfo &info) {
	if (!info.enabled) {
		return QString("выключен");
	} else if (!info.error.isEmpty()) {
		return QString("ошибка");
	}
	return info.loaded ? QString("работает") : QString("ожидает");
}

QString PluginTitle(const Plugin::PluginInfo &info) {
	return info.version.isEmpty()
		? info.name
		: info.name + QString(" v") + info.version;
}

QString CatalogTitle(const Plugin::CatalogEntry &entry) {
	return entry.version.isEmpty()
		? entry.name
		: entry.name + QString(" v") + entry.version;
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

	builder.addDividerText(rpl::single(QString(
		"Плагин — это .py-файл в папке плагинов. Он может декларировать "
		"PLUGIN = {name, version, author, description, permissions}, "
		"подписываться на сообщения через vgx.on('message'), отвечать "
		"через vgx.reply/vgx.send, хранить данные в storage и добавлять "
		"кнопки-команды через vgx.command(). Изменения файлов "
		"подхватываются без перезапуска.")));
}

void BuildInstalled(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto showOther = builder.showOther();
	const auto list = Plugin::Installed();

	builder.addSubsectionTitle(rpl::single(QString("Установленные плагины")));

	if (list.empty()) {
		builder.addDividerText(rpl::single(QString(
			"Плагинов пока нет. Установите их из магазина ниже или "
			"положите .py-файл в папку плагинов.")));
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
		if (!info.permissions.isEmpty()) {
			details.push_back(
				QString("Разрешения: ") + info.permissions.join(", "));
		}
		details.push_back(QString("Файл: ") + file);
		builder.addDividerText(rpl::single(details.join('\n')));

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

void BuildCatalog(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto showOther = builder.showOther();
	const auto weak = base::make_weak(controller);
	const auto entries = Plugin::Catalog();

	builder.addSubsectionTitle(rpl::single(QString("Магазин плагинов")));

	builder.addButton({
		.id = u"vgx/catalogRefresh"_q,
		.title = rpl::single(QString("Обновить каталог")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			if (weak) {
				weak->showToast(QString("Загрузка каталога…"));
			}
			Plugin::RefreshCatalog([=](bool ok, const QString &error) {
				if (!weak) {
					return;
				}
				weak->showToast(ok
					? QString("Каталог обновлён")
					: QString("Не удалось обновить каталог: ") + error);
				if (ok && showOther) {
					showOther(VgxPlugin::Id());
				}
			});
		},
	});

	if (entries.empty()) {
		builder.addDividerText(rpl::single(QString(
			"Каталог недоступен. Нажмите «Обновить каталог» — если "
			"интернет есть, каталог загрузится с GitHub.")));
		return;
	}

	builder.addDividerText(rpl::single(
		QString("Доступно плагинов: %1. Установка кладёт .py-файл в папку "
			"плагинов, и хост подхватывает его сразу.")
			.arg(int(entries.size()))));

	for (const auto &entry : entries) {
		const auto title = CatalogTitle(entry);
		const auto installed = entry.installed;
		builder.addButton({
			.id = u"vgx/store/"_q + entry.file,
			.title = rpl::single(title),
			.st = &st::settingsButtonNoIcon,
			.label = rpl::single(installed
				? QString("установлен")
				: QString("установить")),
			.onClick = [=] {
				if (installed) {
					if (weak) {
						weak->showToast(QString("Плагин уже установлен"));
					}
					return;
				}
				if (weak) {
					weak->showToast(
						QString("Установка: ") + title + QString("…"));
				}
				Plugin::InstallPlugin(entry, [=](bool ok, const QString &error) {
					if (!weak) {
						return;
					}
					weak->showToast(ok
						? QString("Плагин установлен: ") + title
						: QString("Ошибка установки: ") + error);
					if (ok && showOther) {
						showOther(VgxPlugin::Id());
					}
				});
			},
		});

		auto details = QStringList();
		if (!entry.description.isEmpty()) {
			details.push_back(entry.description);
		}
		auto meta = QStringList();
		if (!entry.author.isEmpty()) {
			meta.push_back(QString("автор: ") + entry.author);
		}
		if (entry.bundled) {
			meta.push_back(QString("встроенный"));
		}
		if (!meta.isEmpty()) {
			details.push_back(meta.join(QString(" · ")));
		}
		if (!details.isEmpty()) {
			builder.addDividerText(rpl::single(details.join('\n')));
		}
	}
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
	BuildInstalled(builder);
	builder.addSkip();
	BuildCatalog(builder);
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
}

Type VgxPluginId() {
	return VgxPlugin::Id();
}

} // namespace Settings
