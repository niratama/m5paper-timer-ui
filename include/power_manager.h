#pragma once

#include <Arduino.h>

namespace PowerManager {

// Immediately latch GPIO 2 HIGH to sustain battery power and keep EPD/EXT power OFF.
// Must be the very first call in setup().
void latchMainPower();

// Timestamp (ms since ESP32 timer start) when ultra-early constructor latched GPIO 2.
uint32_t getEarlyLatchMs();

// Check whether the user held Jog UP or Jog DOWN while booting (requests UI redraw).
bool isRedrawJogPressed();

// Read M5Paper v1 battery voltage in millivolts via GPIO 35 ADC (averaged).
uint16_t readBatteryMillivolts();

// Cut main power (GPIO 2 LOW). On battery, MCU powers off immediately.
// On USB power (where power remains supplied), halts safely without looping.
[[noreturn]] void shutdownNow();

}  // namespace PowerManager
