#include <Arduino.h>
#include <Preferences.h>

#include "config.h"
#include "power_manager.h"
#include "touch_gt911.h"
#include "ui_renderer.h"
#include "wifi_webhook.h"

namespace {

int findPresetAt(int16_t x, int16_t y) {
    for (size_t i = 0; i < TIMER_PRESET_COUNT; ++i) {
        const TimerPreset& p = TIMER_PRESETS[i];
        if (x >= p.x && x < (p.x + p.w) && y >= p.y && y < (p.y + p.h)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

}  // namespace

void setup() {
    // 1. Latch main power IMMEDIATELY (GPIO 2 = HIGH) and keep EPD/EXT power OFF
    PowerManager::latchMainPower();

    // Sample jog dial UP/DOWN immediately before user releases it
    const bool redrawRequestedByJog = PowerManager::isRedrawJogPressed();

    // Serial is completely compiled out in release builds (-DAPP_DEBUG_SERIAL=0)
    DBG_BEGIN(115200);
    DBG_PRINTF("=== M5Paper Fast Alexa Timer Boot (early GPIO2 latch @ %lu ms) ===",
               static_cast<unsigned long>(PowerManager::getEarlyLatchMs()));

    // 2. Battery voltage check (GPIO 35 ADC) to prevent brownout boot loops
    const uint16_t batteryMv = PowerManager::readBatteryMillivolts();
    DBG_PRINTF("Battery voltage: %u mV", batteryMv);

    if (batteryMv < BATTERY_CRITICAL_MV) {
        DBG_PRINTF("CRITICAL battery (< %u mV). Immediate shutdown.", BATTERY_CRITICAL_MV);
        PowerManager::shutdownNow();
    }

    // Read NVS state in fast read-only mode
    uint32_t savedUiVersion = 0;
    bool lowBatWarned       = false;
    {
        Preferences prefs;
        if (prefs.begin(NVS_NAMESPACE, true)) {
            savedUiVersion = prefs.getUInt("ui_ver", 0);
            lowBatWarned   = prefs.getBool("low_warn", false);
            prefs.end();
        }
    }

    // Low-battery guard (< 3.4V): never run high-current Wi-Fi
    if (batteryMv < BATTERY_LOW_MV) {
        DBG_PRINTF("LOW battery (< %u mV). Skipping Wi-Fi.", BATTERY_LOW_MV);
        if (!lowBatWarned) {
            Preferences prefs;
            if (prefs.begin(NVS_NAMESPACE, false)) {
                prefs.putBool("low_warn", true);
                prefs.end();
            }
            UiRenderer::drawLowBatteryWarning(batteryMv);
        }
        PowerManager::shutdownNow();
    }

    // Recover automatically from a previously drawn low-battery warning screen
    bool redrawAfterRecovery = false;
    if (lowBatWarned && batteryMv >= BATTERY_RECOVER_MV) {
        Preferences prefs;
        if (prefs.begin(NVS_NAMESPACE, false)) {
            prefs.putBool("low_warn", false);
            prefs.end();
        }
        redrawAfterRecovery = true;
    }

    // 3. Separated UI Redraw Mode (initializes IT8951 only when needed)
    if (redrawRequestedByJog || savedUiVersion != UI_LAYOUT_VERSION || redrawAfterRecovery) {
        DBG_PRINTF("Entering UI Redraw Mode (jog=%d, ver=%lu->%lu, recover=%d)",
                   redrawRequestedByJog,
                   static_cast<unsigned long>(savedUiVersion),
                   static_cast<unsigned long>(UI_LAYOUT_VERSION),
                   redrawAfterRecovery);
        UiRenderer::drawTimerPresetScreen(batteryMv);

        Preferences prefs;
        if (prefs.begin(NVS_NAMESPACE, false)) {
            prefs.putUInt("ui_ver", UI_LAYOUT_VERSION);
            prefs.end();
        }
        PowerManager::shutdownNow();
    }

    // 4. Normal Fast Mode: spawn header status banner FIRST (< 1 ms) so IT8951 power-on
    // overlaps with WiFi.mode(WIFI_STA) (~90 ms) and GT911 init (~11 ms)!
    UiRenderer::startStatusBannerAsync();
    WifiWebhook::startWifiFastAsync();

    // Initialize lightweight GT911 touch driver on I2C (GPIO 21/22)
    if (!TouchGT911::begin()) {
        DBG_PRINTF("GT911 initialization failed. Shutting down.");
        WifiWebhook::stopWifi();
        UiRenderer::finishStatusBannerAndRestore();
        PowerManager::shutdownNow();
    }

    DBG_PRINTF("Touch ready! Waiting up to %lu ms for preset tap...",
               static_cast<unsigned long>(TOUCH_TIMEOUT_MS));

    // 5. Wait for a valid preset tap or timeout
    const uint32_t waitStartMs = millis();
    int selectedIdx            = -1;

    while ((millis() - waitStartMs) < TOUCH_TIMEOUT_MS) {
        TouchGT911::TouchPoint pt;
        if (TouchGT911::readTouch(pt)) {
            DBG_PRINTF("Touch: x=%d, y=%d (raw=%d, %d)", pt.x, pt.y, pt.raw_x, pt.raw_y);
            selectedIdx = findPresetAt(pt.x, pt.y);
            if (selectedIdx >= 0) {
                DBG_PRINTF("Selected preset #%d: %s (%u s)",
                           selectedIdx,
                           TIMER_PRESETS[selectedIdx].duration_text,
                           TIMER_PRESETS[selectedIdx].seconds);
                // Immediately switch top header to "<duration> 送信中..." in parallel with HTTP POST
                UiRenderer::setStatusSending(selectedIdx);
                break;
            }
            // Tap landed outside preset buttons (header/footer/gap): ignore and keep waiting
            delay(150);
            TouchGT911::clearStatus();
        }
        delay(10);
    }

    // 6. Send Home Assistant Webhook in parallel with "送信中..." banner
    if (selectedIdx >= 0) {
        if (WifiWebhook::waitForWifiConnected()) {
            const bool ok = WifiWebhook::sendTimerWebhook(TIMER_PRESETS[selectedIdx]);
            DBG_PRINTF("Webhook %s (total boot-to-done: %lu ms)",
                       ok ? "SUCCEEDED" : "FAILED",
                       static_cast<unsigned long>(millis()));
        }
    } else {
        DBG_PRINTF("No preset tapped within %lu ms timeout.",
                   static_cast<unsigned long>(TOUCH_TIMEOUT_MS));
    }

    // 7. Stop Wi-Fi, restore standby header ("ALEXA TIMER"), and cut main power (GPIO 2 = LOW)
    WifiWebhook::stopWifi();
    UiRenderer::finishStatusBannerAndRestore();
    PowerManager::shutdownNow();
}

void loop() {
    // Never reached; setup() always ends with PowerManager::shutdownNow()
}
