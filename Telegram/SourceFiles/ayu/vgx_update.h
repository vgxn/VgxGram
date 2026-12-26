// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

namespace Window {
class SessionController;
} // namespace Window

namespace VgxUpdate {

inline constexpr auto kDefaultFeedUrl
	= "https://github.com/vgxn/VgxGram/releases/latest/download/update.json";

// Starts a feed check. Returns false if another check or download is running.
// When `interactive` is false, network or feed errors stay silent.
bool CheckForUpdates(Window::SessionController *controller, bool interactive);

// Schedules the delayed startup check when automatic updates are enabled.
void Init();

} // namespace VgxUpdate
