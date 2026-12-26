// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#include "ayu/features/fake_status/fake_status.h"

#include "api/api_send_progress.h"
#include "apiwrap.h"
#include "base/timer.h"
#include "core/application.h"
#include "data/data_peer.h"
#include "history/history.h"
#include "main/main_session.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

namespace AyuFeatures::FakeStatus {
namespace {

constexpr auto kLoopInterval = crl::time(4800);

void Tick() {
	const auto &settings = AyuSettings::getInstance();
	if (!settings.fakeStatusLoop()) {
		return;
	}
	const auto type = settings.fakeStatusType();
	if (type == FakeStatusType::Off) {
		return;
	}
	const auto window = Core::App().activeWindow();
	if (!window) {
		return;
	}
	const auto controller = window->sessionController();
	if (!controller) {
		return;
	}
	const auto history = controller->activeChatCurrent().owningHistory();
	if (!history) {
		return;
	}
	SendNow(&controller->session(), history);
}

} // namespace

Api::SendProgressType MapType(FakeStatusType type) {
	using Api::SendProgressType;
	switch (type) {
	case FakeStatusType::RecordVoice: return SendProgressType::RecordVoice;
	case FakeStatusType::ChooseSticker: return SendProgressType::ChooseSticker;
	case FakeStatusType::RecordVideo: return SendProgressType::RecordVideo;
	case FakeStatusType::Off:
	default:
		return SendProgressType::Typing;
	}
}

bool SendNow(not_null<Main::Session*> session, History *history) {
	const auto type = AyuSettings::getInstance().fakeStatusType();
	if (!history || type == FakeStatusType::Off) {
		return false;
	}
	const auto peer = history->peer;
	if (!peer || peer->isSelf()
		|| (peer->isChannel() && !peer->isMegagroup())) {
		return false;
	}
	session->sendProgressManager().sendCustom(history, MapType(type));
	return true;
}

void Start() {
	static auto timer = base::Timer([] {
		Tick();
	});
	timer.callEach(kLoopInterval);
}

} // namespace AyuFeatures::FakeStatus
