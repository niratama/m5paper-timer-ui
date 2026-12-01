#include "power_manager.h"

#include <driver/gpio.h>
#include <esp_timer.h>

#include "config.h"

namespace {

int64_t g_earlyLatchUs = 0;

// Runs in ESP-IDF do_global_ctors() BEFORE app_main() / initArduino() / setup(),
// latching GPIO 2 as early as physically possible so the side button only needs a short press.
__attribute__((constructor(101))) void earlyLatchMainPower() {
    gpio_set_direction(static_cast<gpio_num_t>(PIN_MAIN_PWR), GPIO_MODE_OUTPUT);
    gpio_set_level(static_cast<gpio_num_t>(PIN_MAIN_PWR), 1);
    g_earlyLatchUs = esp_timer_get_time();
}

}  // namespace

namespace PowerManager {

void latchMainPower() {
    // Reinforce main power hold via Arduino API
    pinMode(PIN_MAIN_PWR, OUTPUT);
    digitalWrite(PIN_MAIN_PWR, HIGH);

    // Explicitly keep E-Paper and Grove/External 5V rails powered OFF during normal boot
    pinMode(PIN_EPD_PWR, OUTPUT);
    digitalWrite(PIN_EPD_PWR, LOW);
    pinMode(PIN_EXT_PWR, OUTPUT);
    digitalWrite(PIN_EXT_PWR, LOW);

    // Jog dial pins (hardware pull-ups on M5Paper v1, input-only GPIOs)
    pinMode(PIN_JOG_UP, INPUT);
    pinMode(PIN_JOG_PUSH, INPUT);
    pinMode(PIN_JOG_DOWN, INPUT);
}

uint32_t getEarlyLatchMs() {
    return static_cast<uint32_t>(g_earlyLatchUs / 1000);
}

bool isRedrawJogPressed() {
    return (digitalRead(PIN_JOG_UP) == LOW) || (digitalRead(PIN_JOG_DOWN) == LOW);
}

uint16_t readBatteryMillivolts() {
    analogReadResolution(12);
    analogSetPinAttenuation(PIN_BAT_ADC, ADC_11db);

    uint32_t sumMv = 0;
    for (uint8_t i = 0; i < BATTERY_ADC_SAMPLES; ++i) {
        sumMv += analogReadMilliVolts(PIN_BAT_ADC);
    }

    const float avgPinMv = static_cast<float>(sumMv) / static_cast<float>(BATTERY_ADC_SAMPLES);
    return static_cast<uint16_t>(avgPinMv * BATTERY_ADC_SCALE + 0.5f);
}

[[noreturn]] void shutdownNow() {
    // Ensure auxiliary power rails are off before cutting main power
    digitalWrite(PIN_EPD_PWR, LOW);
    digitalWrite(PIN_EXT_PWR, LOW);

    DBG_PRINTF("Shutdown: setting GPIO %u LOW", PIN_MAIN_PWR);
    DBG_FLUSH();

    digitalWrite(PIN_MAIN_PWR, LOW);

    // When running on battery, power is physically cut here.
    // When powered via USB Type-C, M5Paper hardware keeps 3.3V active regardless of GPIO 2.
    delay(150);
    DBG_PRINTF("Still powered (USB connected). Halting cleanly; press Reset or unplug USB to test battery cutoff.");
    DBG_FLUSH();

    while (true) {
        delay(1000);
    }
}

}  // namespace PowerManager
