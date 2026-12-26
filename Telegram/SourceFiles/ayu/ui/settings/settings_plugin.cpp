// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/ui/settings/settings_plugin.h"

#include "ayu/ayu_settings.h"
#include "ayu/features/plugin/plugin.h"
#include "ayu/ui/settings/ayu_builder.h"
#include "ayu/ui/settings/settings_main.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include <QtGui/QGuiApplication>

namespace Settings {

using namespace Builder;
using namespace AyuBuilder;

namespace {

void BuildPlugins(SectionBuilder &builder, AyuSectionBuilder &ayu) {
	auto *settings = &AyuSettings::getInstance();
	const auto controller = builder.controller();

	builder.addSubsectionTitle(rpl::single(QString(
		"Плагины на Python и Lua (через встроенный рантайм)")));

	ayu.addSettingToggle({
		.id = u"vgx/pluginApiEnabled"_q,
		.title = rpl::single(QString("Плагинный API")),
		.getter = &AyuSettings::pluginApiEnabled,
		.setter = &AyuSettings::setPluginApiEnabled,
	});

	builder.addDividerText(AyuFeatures::Plugin::StatusValue());

	builder.addButton({
		.id = u"vgx/pluginRestart"_q,
		.title = rpl::single(QString("Перезапустить плагины")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			AyuFeatures::Plugin::Restart();
			controller->showToast(
				settings->pluginApiEnabled()
					? QString("Плагины перезапускаются…")
					: QString("Сначала включите плагинный API"));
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
