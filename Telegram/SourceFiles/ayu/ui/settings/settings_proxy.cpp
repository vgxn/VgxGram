// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/ui/settings/settings_proxy.h"

#include "ayu/ayu_settings.h"
#include "ayu/features/proxy/auto_proxy.h"
#include "ayu/ui/settings/ayu_builder.h"
#include "ayu/ui/settings/settings_main.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>

namespace Settings {

using namespace Builder;
using namespace AyuBuilder;

namespace {

void BuildAutoProxy(SectionBuilder &builder, AyuSectionBuilder &ayu) {
	auto *settings = &AyuSettings::getInstance();
	const auto controller = builder.controller();

	builder.addSubsectionTitle(rpl::single(QString(
		"Встроенный прокси tg-ws-proxy")));

	ayu.addSettingToggle({
		.id = u"vgx/autoProxyEnabled"_q,
		.title = rpl::single(QString("Автоматический прокси")),
		.getter = &AyuSettings::autoProxyEnabled,
		.setter = &AyuSettings::setAutoProxyEnabled,
	});

	const auto ports = std::vector<int>{ 1443, 2443, 3443, 4443 };
	auto portOptions = std::vector<QString>();
	for (const auto port : ports) {
		portOptions.push_back(QString::number(port));
	}
	auto portIndex = 0;
	const auto currentPort = settings->autoProxyPort();
	for (auto i = 0; i != int(ports.size()); ++i) {
		if (ports[i] == currentPort) {
			portIndex = i;
		}
	}
	ayu.addChooseButton({
		.id = u"vgx/autoProxyPort"_q,
		.title = rpl::single(QString("Локальный порт")),
		.boxTitle = rpl::single(QString("Порт локального прокси")),
		.initialSelection = portIndex,
		.options = std::move(portOptions),
		.setter = [=](int index) {
			if (index < 0 || index >= int(ports.size())) {
				return;
			}
			settings->setAutoProxyPort(ports[index]);
			AyuFeatures::AutoProxy::Restart();
		},
	});

	builder.addDividerText(AyuFeatures::AutoProxy::StatusValue());

	builder.addButton({
		.id = u"vgx/autoProxyRestart"_q,
		.title = rpl::single(QString("Перезапустить прокси")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			AyuFeatures::AutoProxy::Restart();
			controller->showToast(
				settings->autoProxyEnabled()
					? QString("Прокси перезапускается…")
					: QString("Сначала включите автоматический прокси"));
		},
	});

	builder.addButton({
		.id = u"vgx/autoProxyCopyLink"_q,
		.title = rpl::single(QString("Скопировать MTProto-ссылку")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			const auto link = AyuFeatures::AutoProxy::Link();
			if (link.isEmpty()) {
				controller->showToast(
					QString("Ссылка появится после первого включения прокси"));
				return;
			}
			if (const auto clipboard = QGuiApplication::clipboard()) {
				clipboard->setText(link);
			}
			controller->showToast(QString("MTProto-ссылка скопирована"));
		},
	});

	builder.addDividerText(rpl::single(QString(
		"Прокси поднимается на 127.0.0.1 и автоматически применяется для "
		"подключения к Telegram. Секрет генерируется случайно и хранится в "
		"настройках VgxGram.")));
}

const auto kMeta = BuildHelper({
	.id = VgxProxy::Id(),
	.parentId = AyuMain::Id(),
	.title = QString("Прокси"),
	.icon = &st::menuIconNetwork,
}, [](SectionBuilder &builder) {
	auto ayu = AyuSectionBuilder(builder);

	builder.addSkip();
	BuildAutoProxy(builder, ayu);
	builder.addSkip();
});

} // namespace

rpl::producer<QString> VgxProxy::title() {
	return rpl::single(QString("Прокси"));
}

VgxProxy::VgxProxy(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

void VgxProxy::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kMeta.build);
	Ui::ResizeFitChild(this, content);
}

Type VgxProxyId() {
	return VgxProxy::Id();
}

} // namespace Settings
