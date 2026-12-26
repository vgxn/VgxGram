// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/ui/settings/settings_bubbles.h"

#include "ayu/ayu_settings.h"
#include "ayu/ui/settings/ayu_builder.h"
#include "ayu/ui/settings/settings_main.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

namespace Settings {

using namespace Builder;
using namespace AyuBuilder;

namespace {

void BuildBubbleStyles(SectionBuilder &builder, AyuSectionBuilder &ayu) {
	auto *settings = &AyuSettings::getInstance();

	builder.addSubsectionTitle(rpl::single(QString("Стиль пузырей сообщений")));

	const auto options = std::vector<QString>{
		QString("По умолчанию"),
		QString("Olivia Rodrigo"),
		QString("Утенок с лягушкой"),
		QString("Кот-силач"),
		QString("Капибара"),
		QString("Лягушка"),
		QString("Кот с собакой"),
		QString("Фейспалм"),
		QString("Влюбленный"),
	};

	ayu.addChooseButton({
		.id = u"vgx/messageBubbleStyle"_q,
		.title = rpl::single(QString("Выбрать стиль")),
		.boxTitle = rpl::single(QString("Стиль пузырей сообщений")),
		.initialSelection = static_cast<int>(settings->messageBubbleStyle()),
		.options = options,
		.setter = [=](int index) {
			AyuSettings::getInstance().setMessageBubbleStyle(
				static_cast<MessageBubbleStyle>(index));
		},
	});

	builder.addDividerText(rpl::single(QString(
		"Стиль применяется только к вашим (исходящим) сообщениям и делает "
		"пузырь как в TikTok: скруглённый пузырь без хвостика, цвет пузыря, "
		"текста, времени и ссылок, тонкая двойная рамка с акцентами по углам "
		"и персонаж-стикер в левом верхнем углу. Выбор применяется сразу ко "
		"всем чатам, а ещё стиль можно сменить из меню сообщения "
		"«Стиль пузыря». Входящие сообщения остаются в цветах темы.")));
}

const auto kMeta = BuildHelper({
	.id = VgxBubbles::Id(),
	.parentId = AyuMain::Id(),
	.title = QString("Пузыри сообщений"),
	.icon = &st::menuIconPalette,
}, [](SectionBuilder &builder) {
	auto ayu = AyuSectionBuilder(builder);

	builder.addSkip();
	BuildBubbleStyles(builder, ayu);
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
