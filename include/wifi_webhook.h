#pragma once

#include <Arduino.h>

#include "config.h"

namespace WifiWebhook {

// Start asynchronous Wi-Fi STA connection using Static IP + Channel/BSSID when configured.
// Call as early as possible in setup() so connection runs in parallel with touch input.
void startWifiFastAsync();

// Wait until Wi-Fi is connected (with automatic fallback to full scan if BSSID/channel fails).
bool waitForWifiConnected();

// Send selected timer preset to Home Assistant Webhook via HTTP POST (JSON).
// Returns true on HTTP 2xx response.
bool sendTimerWebhook(const TimerPreset& preset);

// Gracefully turn off Wi-Fi radio before cutting main power.
void stopWifi();

}  // namespace WifiWebhook
