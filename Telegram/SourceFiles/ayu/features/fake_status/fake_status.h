// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#pragma once

#include "api/api_send_progress.h"
#include "ayu/ayu_settings.h"

class History;

namespace Main {
class Session;
} // namespace Main

namespace AyuFeatures::FakeStatus {

// Starts the background loop that repeats the configured fake status
// in the currently opened chat while the setting is enabled.
void Start();

// Sends the configured fake status once to the given history.
// Returns false when the chat cannot receive the action.
bool SendNow(not_null<Main::Session*> session, History *history);

[[nodiscard]] Api::SendProgressType MapType(FakeStatusType type);

} // namespace AyuFeatures::FakeStatus
