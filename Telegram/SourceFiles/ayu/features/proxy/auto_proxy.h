// This is the source code of VgxGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
#pragma once

#include "rpl/producer.h"

#include <QtCore/QString>

namespace AyuFeatures::AutoProxy {

// Registers the shutdown hook and schedules a delayed start if the
// automatic proxy is enabled in the settings.
void Init();

// Starts the embedded tg-ws-proxy runtime and applies it as the current
// connection proxy. Idempotent, does nothing when the setting is off.
void Start();

// Stops the runtime and, if our proxy is currently selected, restores
// the system proxy settings.
void Stop();

// Called by AyuSettings whenever the enable toggle changes.
void OnEnabledChanged();

// Stops the runtime, restores the network state, starts it again when enabled.
void Restart();

// Kills the runtime on application exit without touching proxy settings.
void Shutdown();

// Human-readable status of the embedded proxy, reactive for the UI.
[[nodiscard]] rpl::producer<QString> StatusValue();
[[nodiscard]] QString StatusText();

// True while the embedded proxy process is running.
[[nodiscard]] bool Running();

// tg://proxy link for the running configuration, empty when no secret yet.
[[nodiscard]] QString Link();

} // namespace AyuFeatures::AutoProxy
