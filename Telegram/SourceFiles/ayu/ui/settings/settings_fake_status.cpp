// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/ui/settings/settings_fake_status.h"

#include "ayu/ayu_settings.h"
#include "ayu/features/fake_status/fake_status.h"
#include "ayu/ui/settings/ayu_builder.h"
#include "ayu/ui/settings/settings_main.h"
#include "history/history.h"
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

void BuildFakeStatuses(SectionBuilder &builder, AyuSectionBuilder &ayu) {
	auto *settings = &AyuSettings::getInstance();
	const auto controller = builder.controller();

	builder.addSubsectionTitle(rpl::single(QString("Показываемый статус")));

	const auto options = std::vector<QString>{
		QString("Нет (обычный набор текста)"),
		QString("Запись голосового сообщения"),
		QString("Выбор стикера"),
		QString("Запись видео"),
	};

	ayu.addChooseButton({
		.id = u"vgx/fakeStatusType"_q,
		.title = rpl::single(QString("Тип статуса")),
		.boxTitle = rpl::single(QString("Тип статуса")),
		.initialSelection = static_cast<int>(settings->fakeStatusType()),
		.options = options,
		.setter = [=](int index) {
			AyuSettings::getInstance().setFakeStatusType(
				static_cast<FakeStatusType>(index));
		},
	});

	ayu.addSettingToggle({
		.id = u"vgx/fakeStatusLoop"_q,
		.title = rpl::single(QString("Повторять статус в открытом чате")),
		.getter = &AyuSettings::fakeStatusLoop,
		.setter = &AyuSettings::setFakeStatusLoop,
	});

	builder.addButton({
		.id = u"vgx/fakeStatusSendNow"_q,
		.title = rpl::single(QString("Отправить статус сейчас")),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			const auto history = controller->activeChatCurrent().owningHistory();
			const auto ok = AyuFeatures::FakeStatus::SendNow(
				&controller->session(),
				history);
			controller->showToast(ok
				? QString("Статус отправлен")
				: QString("Нет открытого чата или статус выключен"));
		},
	});

	ayu.addSectionDivider();
	builder.addSubsectionTitle(rpl::single(QString("Печатает")));

	ayu.addSettingToggle({
		.id = u"vgx/disableTypingStatus"_q,
		.title = rpl::single(QString("Отключить статус «печатает»")),
		.getter = &AyuSettings::disableTypingStatus,
		.setter = &AyuSettings::setDisableTypingStatus,
	});
}

const auto kMeta = BuildHelper({
	.id = VgxFakeStatus::Id(),
	.parentId = AyuMain::Id(),
	.title = QString("Статусы"),
	.icon = &st::menuIconChatBubble,
}, [](SectionBuilder &builder) {
	auto ayu = AyuSectionBuilder(builder);

	builder.addSkip();
	BuildFakeStatuses(builder, ayu);
	builder.addSkip();
});

} // namespace

rpl::producer<QString> VgxFakeStatus::title() {
	return rpl::single(QString("Статусы"));
}

VgxFakeStatus::VgxFakeStatus(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

void VgxFakeStatus::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kMeta.build);
	Ui::ResizeFitChild(this, content);
}

Type VgxFakeStatusId() {
	return VgxFakeStatus::Id();
}

} // namespace Settings
