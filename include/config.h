#pragma once

#include <Arduino.h>

// =============================================================================
// Debug Logging Macro (compiled out completely in release build)
// =============================================================================
#ifndef APP_DEBUG_SERIAL
#define APP_DEBUG_SERIAL 0
#endif

#if APP_DEBUG_SERIAL
#define DBG_BEGIN(baud) Serial.begin(baud)
#define DBG_PRINTF(fmt, ...) Serial.printf("[%lu ms] " fmt "\n", millis(), ##__VA_ARGS__)
#define DBG_FLUSH() Serial.flush()
#else
#define DBG_BEGIN(baud) ((void)0)
#define DBG_PRINTF(fmt, ...) ((void)0)
#define DBG_FLUSH() ((void)0)
#endif

// =============================================================================
// M5Paper v1 Pin Definitions
// =============================================================================
constexpr uint8_t PIN_MAIN_PWR  = 2;   // Main power hold (HIGH = keep power on, LOW = cut off)
constexpr uint8_t PIN_EXT_PWR   = 5;   // External / Grove 5V power enable
constexpr uint8_t PIN_EPD_PWR   = 23;  // IT8951 E-Paper power enable

constexpr uint8_t PIN_I2C_SDA   = 21;  // Internal I2C SDA (GT911, BM8563, SHT30)
constexpr uint8_t PIN_I2C_SCL   = 22;  // Internal I2C SCL
constexpr uint8_t PIN_TOUCH_INT = 36;  // GT911 interrupt pin (input only)

constexpr uint8_t PIN_JOG_UP    = 37;  // Jog dial UP (active LOW)
constexpr uint8_t PIN_JOG_PUSH  = 38;  // Jog dial PUSH / Power-on button (active LOW)
constexpr uint8_t PIN_JOG_DOWN  = 39;  // Jog dial DOWN (active LOW)

constexpr uint8_t PIN_BAT_ADC   = 35;  // Battery voltage ADC (voltage divider ~1/2)

// =============================================================================
// Timing & Safety Constants
// =============================================================================
constexpr uint32_t TOUCH_TIMEOUT_MS         = 12000;  // Auto shutdown timeout if no preset tapped
constexpr uint32_t WIFI_FAST_TIMEOUT_MS     = 2500;   // Fast static channel/BSSID connect timeout
constexpr uint32_t WIFI_FALLBACK_TIMEOUT_MS = 5000;   // Fallback full-scan connect timeout
constexpr uint32_t HTTP_CONNECT_TIMEOUT_MS  = 2500;   // Webhook TCP connect timeout
constexpr uint32_t HTTP_READ_TIMEOUT_MS     = 3500;   // Webhook HTTP response timeout

// Battery voltage thresholds (mV)
constexpr uint16_t BATTERY_LOW_MV           = 3400;   // Below this: skip Wi-Fi, warn once & shutdown
constexpr uint16_t BATTERY_CRITICAL_MV      = 3250;   // Below this: immediate shutdown without EPD
constexpr uint16_t BATTERY_RECOVER_MV       = 3600;   // Clear low-battery warning flag above this
constexpr float    BATTERY_ADC_SCALE        = 2.0f;   // M5Paper v1 resistor divider multiplier (1/0.5)
constexpr uint8_t  BATTERY_ADC_SAMPLES      = 8;

// NVS storage namespace & UI layout version
// Increment UI_LAYOUT_VERSION whenever presets or layout change to auto-redraw once on next boot.
constexpr const char* NVS_NAMESPACE         = "m5timer";
constexpr uint32_t    UI_LAYOUT_VERSION     = 4;

// =============================================================================
// Portrait Screen & Preset Button Grid (540 x 960)
// =============================================================================
constexpr int16_t SCREEN_WIDTH  = 540;
constexpr int16_t SCREEN_HEIGHT = 960;

// M5GFX rotation for Portrait mode (0 = USB port at bottom, jog dial on right-top)
constexpr uint8_t DISPLAY_ROTATION = 0;

// Button grid geometry: 2 columns x 3 rows
constexpr int16_t GRID_MARGIN_X = 24;
constexpr int16_t GRID_START_Y  = 124;
constexpr int16_t GRID_GAP_X    = 20;
constexpr int16_t GRID_GAP_Y    = 20;
constexpr int16_t BTN_W         = 236;  // (540 - 24*2 - 20) / 2
constexpr int16_t BTN_H         = 240;  // 3 * 240 + 2 * 20 = 760 -> y: 124..884

struct TimerPreset {
    int16_t     x;
    int16_t     y;
    int16_t     w;
    int16_t     h;
    uint16_t    seconds;
    const char* main_label;     // Large primary number text
    const char* unit_label;     // Japanese unit or sub-label
    const char* duration_text;  // Payload text for Alexa (e.g., "1分30秒")
};

constexpr int16_t COL0_X = GRID_MARGIN_X;
constexpr int16_t COL1_X = GRID_MARGIN_X + BTN_W + GRID_GAP_X;
constexpr int16_t ROW0_Y = GRID_START_Y;
constexpr int16_t ROW1_Y = GRID_START_Y + (BTN_H + GRID_GAP_Y);
constexpr int16_t ROW2_Y = GRID_START_Y + 2 * (BTN_H + GRID_GAP_Y);

// 6 Presets: 0:30 / 0:45 / 1:00 / 1:30 / 3:00 / 5:00
constexpr TimerPreset TIMER_PRESETS[] = {
    {COL0_X, ROW0_Y, BTN_W, BTN_H,  30, "0:30", "30秒",   "30秒"},
    {COL1_X, ROW0_Y, BTN_W, BTN_H,  45, "0:45", "45秒",   "45秒"},
    {COL0_X, ROW1_Y, BTN_W, BTN_H,  60, "1:00", "1分",    "1分"},
    {COL1_X, ROW1_Y, BTN_W, BTN_H,  90, "1:30", "1分30秒", "1分30秒"},
    {COL0_X, ROW2_Y, BTN_W, BTN_H, 180, "3:00", "3分",    "3分"},
    {COL1_X, ROW2_Y, BTN_W, BTN_H, 300, "5:00", "5分",    "5分"},
};

constexpr size_t TIMER_PRESET_COUNT = sizeof(TIMER_PRESETS) / sizeof(TIMER_PRESETS[0]);
