// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/ui/settings/settings_bubbles.h"

#include "ayu/ui/settings/settings_main.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "styles/style_menu_icons.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

namespace Settings {

using namespace Builder;

namespace {

void BuildBubbleStyles(SectionBuilder &builder) {
	builder.addSubsectionTitle(rpl::single(QString("Стиль пузырей сообщений")));

	builder.addDividerText(rpl::single(QString(
		"Стиль выбирается прямо в чате: нажмите правой кнопкой мыши на "
		"сообщение и откройте «Стиль пузыря». Стиль применяется к вашим "
		"(исходящим) сообщениям и делает пузырь как в TikTok: скруглённый "
		"пузырь без хвостика, цвет пузыря, текста, времени и ссылок, тонкая "
		"двойная рамка с акцентами по углам и персонаж-стикер в левом верхнем "
		"углу. Выбор применяется сразу ко всем чатам. Входящие сообщения "
		"остаются в цветах темы.")));
}

const auto kMeta = BuildHelper({
	.id = VgxBubbles::Id(),
	.parentId = AyuMain::Id(),
	.title = QString("Пузыри сообщений"),
	.icon = &st::menuIconPalette,
}, [](SectionBuilder &builder) {
	builder.addSkip();
	BuildBubbleStyles(builder);
	builder.addSkip();
});

} // namespace

rpl::producer<QString> VgxBubbles::title() {
	return rpl::single(QString("Пузыри сообщений"));
}

VgxBubbles::VgxBubbles(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

void VgxBubbles::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kMeta.build);
	Ui::ResizeFitChild(this, content);
}

Type VgxBubblesId() {
	return VgxBubbles::Id();
}

} // namespace Settings
