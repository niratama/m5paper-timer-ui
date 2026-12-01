#pragma once

#include <Arduino.h>

namespace UiRenderer {

// Power on IT8951, draw the 6-button Portrait Alexa Timer preset UI,
// wait for display completion (waitDisplay + settling delay), and return.
void drawTimerPresetScreen(uint16_t batteryMv);

// Power on IT8951, draw a low-battery charge warning screen,
// wait for display completion, and return.
void drawLowBatteryWarning(uint16_t batteryMv);

// Start background Core 0 worker that initializes IT8951 without clearing the screen
// and switches the top header strip (y: 0..96) to an inverted "● タッチ受付中" banner.
// Does NOT touch I2C or block GT911 touch polling / Wi-Fi connection.
void startStatusBannerAsync();

// Request the top header strip to show "<preset> 送信中..." while Webhook runs.
void setStatusSending(int presetIndex);

// Restore the top header strip to standby white "ALEXA TIMER" cleanly (ghost-free),
// wait for EPD completion, and terminate the background worker before power cutoff.
void finishStatusBannerAndRestore();

}  // namespace UiRenderer
