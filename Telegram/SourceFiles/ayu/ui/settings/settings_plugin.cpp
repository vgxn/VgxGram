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
	} else if (!Plugin::MissingPermissions(
			info.permissions,
			info.grantedPermissions).isEmpty()) {
		return QString("требует разрешения");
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
		"кнопки-команды через vgx.command(). Разрешения из манифеста "
		"проверяются: без messages:read плагин не видит текст, без "
		"messages:send не может отправлять. Изменения файлов "
		"подхватываются без перезапуска.")));
}

void BuildInstalled(SectionBuilder &builder) {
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
		const auto missing = Plugin::MissingPermissions(
			info.permissions,
			info.grantedPermissions);
		if (!missing.isEmpty()) {
			details.push_back(QString(
				"Не хватает разрешений: ") + missing.join(", "));
		}
		details.push_back(QString("Файл: ") + file);
		builder.addDividerText(rpl::single(details.join('\n')));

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
	BuildInstalled(builder);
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
