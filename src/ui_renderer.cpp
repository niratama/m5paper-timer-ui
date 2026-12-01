#include "ui_renderer.h"

#include <lgfx/v1/LGFXBase.hpp>
#include <lgfx/v1/lgfx_fonts.hpp>
#include <lgfx/v1/panel/Panel_IT8951.hpp>
#include <lgfx/v1/platforms/esp32/Bus_SPI.hpp>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "config.h"
#include "ui_labels.h"

namespace UiRenderer {

namespace {

constexpr int16_t  HEADER_HEIGHT = 96;  // Above the y=98 divider line
constexpr uint8_t  PIN_SD_CS     = 4;   // Shared SPI bus SD card CS (keep deselected)
constexpr uint16_t COLOR_BLACK   = TFT_BLACK;
constexpr uint16_t COLOR_WHITE   = TFT_WHITE;
constexpr uint16_t COLOR_SHADOW  = TFT_LIGHTGRAY;
constexpr uint16_t COLOR_DIVIDER = TFT_DARKGRAY;
constexpr uint16_t COLOR_MUTED   = 0x4208;  // RGB565 dark gray

// Lightweight IT8951-only LGFX device:
// - Avoids linking M5GFX multi-board autodetect and unused panel/touch drivers
// - Avoids I2C conflict with TouchGT911 (Wire on Core 1)
// - Supports both full-clear init (UI redraw) and no-clear init (partial status banner)
class FastEpdPanel : public lgfx::LGFX_Device {
    lgfx::Bus_SPI      _bus;
    lgfx::Panel_IT8951 _panel;

public:
    FastEpdPanel() {
        {
            auto cfg        = _bus.config();
            cfg.spi_host    = SPI3_HOST;
            cfg.dma_channel = 1;
            cfg.freq_write  = 40000000;
            cfg.freq_read   = 20000000;
            cfg.pin_mosi    = GPIO_NUM_12;
            cfg.pin_miso    = GPIO_NUM_13;
            cfg.pin_sclk    = GPIO_NUM_14;
            cfg.pin_dc      = -1;
            cfg.spi_3wire   = false;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            auto cfg            = _panel.config();
            cfg.panel_width     = 960;
            cfg.panel_height    = 540;
            cfg.pin_cs          = GPIO_NUM_15;
            cfg.pin_rst         = GPIO_NUM_23;
            cfg.pin_busy        = GPIO_NUM_27;
            cfg.offset_rotation = 3;
            _panel.config(cfg);
        }
        setPanel(&_panel);
    }

    bool initFullClear() {
        pinMode(PIN_SD_CS, OUTPUT);
        digitalWrite(PIN_SD_CS, HIGH);
        return init_impl(true, true);
    }

    bool initNoClear() {
        pinMode(PIN_SD_CS, OUTPUT);
        digitalWrite(PIN_SD_CS, HIGH);
        return init_impl(true, false);
    }
};

// Transparent 1-bit bitmap draw using uint16_t (RGB565) so background pixels are untouched
void drawLabelCentered(lgfx::LGFX_Device& display,
                       const MonoBitmapLabel& label,
                       int16_t cx,
                       int16_t cy,
                       uint16_t fgColor) {
    const int16_t x = cx - static_cast<int16_t>(label.width) / 2;
    const int16_t y = cy - static_cast<int16_t>(label.height) / 2;
    display.drawBitmap(x, y, label.data, label.width, label.height, fgColor);
}

void drawStandbyHeader(lgfx::LGFX_Device& display) {
    display.fillRect(0, 0, SCREEN_WIDTH, HEADER_HEIGHT, COLOR_WHITE);
    drawLabelCentered(display, UiLabels::LABEL_HEADER_TITLE, SCREEN_WIDTH / 2, 50, COLOR_BLACK);
}

void drawActiveHeaderBitmap(lgfx::LGFX_Device& display, const MonoBitmapLabel& label) {
    display.fillRect(0, 0, SCREEN_WIDTH, HEADER_HEIGHT, COLOR_BLACK);
    drawLabelCentered(display, label, SCREEN_WIDTH / 2, HEADER_HEIGHT / 2, COLOR_WHITE);
}

void drawThickRoundRect(lgfx::LGFX_Device& display,
                        int16_t x,
                        int16_t y,
                        int16_t w,
                        int16_t h,
                        int16_t r,
                        uint8_t thickness,
                        uint16_t color) {
    for (uint8_t i = 0; i < thickness; ++i) {
        display.drawRoundRect(x + i, y + i, w - 2 * i, h - 2 * i, (r > i) ? (r - i) : 0, color);
    }
}

void finishDisplayAndWait(lgfx::LGFX_Device& display) {
    display.endWrite();
    display.display();
    display.waitDisplay();
    // Extra settling margin to avoid partial-refresh artifacts upon abrupt power cutoff
    delay(600);
}

// =============================================================================
// Background Status Banner Worker (Core 0)
// =============================================================================
enum class BannerState : uint8_t {
    NONE = 0,
    READY,
    SENDING,
    RESTORE_AND_EXIT,
};

TaskHandle_t      g_bannerTask     = nullptr;
SemaphoreHandle_t g_bannerMutex    = nullptr;
SemaphoreHandle_t g_bannerDoneSem  = nullptr;
BannerState       g_targetState    = BannerState::NONE;
int               g_sendingPreset  = -1;

void bannerWorkerTask(void* /*param*/) {
    FastEpdPanel epd;
    if (!epd.initNoClear()) {
        DBG_PRINTF("Banner EPD initNoClear failed");
        xSemaphoreGive(g_bannerDoneSem);
        g_bannerTask = nullptr;
        vTaskDelete(nullptr);
        return;
    }

    epd.setRotation(DISPLAY_ROTATION);
    DBG_PRINTF("Banner EPD ready");

    BannerState drawnState = BannerState::NONE;
    bool headerModified    = false;

    while (true) {
        BannerState desired = BannerState::NONE;
        int presetIdx       = -1;

        xSemaphoreTake(g_bannerMutex, portMAX_DELAY);
        desired   = g_targetState;
        presetIdx = g_sendingPreset;
        xSemaphoreGive(g_bannerMutex);

        if (desired == BannerState::READY && drawnState == BannerState::NONE) {
            // Cold-booted IT8951 starts with 0x00 (black) in its internal previous-frame buffer,
            // so DU/DU4 would treat black pixels as unchanged. Use GC16 (epd_quality) on the
            // header strip for the first draw to guarantee a crisp black banner and sync the buffer.
            epd.setEpdMode(lgfx::epd_mode_t::epd_quality);
            epd.startWrite();
            drawActiveHeaderBitmap(epd, UiLabels::LABEL_STATUS_READY);
            epd.endWrite();
            epd.display(0, 0, SCREEN_WIDTH, HEADER_HEIGHT);
            epd.waitDisplay();
            drawnState     = BannerState::READY;
            headerModified = true;
            DBG_PRINTF("Banner updated: READY");
        } else if (desired == BannerState::SENDING && drawnState != BannerState::SENDING &&
                   presetIdx >= 0 && presetIdx < static_cast<int>(TIMER_PRESET_COUNT)) {
            epd.setEpdMode(headerModified ? lgfx::epd_mode_t::epd_fast : lgfx::epd_mode_t::epd_quality);
            epd.startWrite();
            drawActiveHeaderBitmap(epd, UiLabels::SENDING_LABELS[presetIdx]);
            epd.endWrite();
            epd.display(0, 0, SCREEN_WIDTH, HEADER_HEIGHT);
            epd.waitDisplay();
            drawnState     = BannerState::SENDING;
            headerModified = true;
            DBG_PRINTF("Banner updated: SENDING (#%d)", presetIdx);
        } else if (desired == BannerState::RESTORE_AND_EXIT) {
            if (presetIdx >= 0 && presetIdx < static_cast<int>(TIMER_PRESET_COUNT) &&
                drawnState != BannerState::SENDING) {
                epd.setEpdMode(headerModified ? lgfx::epd_mode_t::epd_fast
                                              : lgfx::epd_mode_t::epd_quality);
                epd.startWrite();
                drawActiveHeaderBitmap(epd, UiLabels::SENDING_LABELS[presetIdx]);
                epd.endWrite();
                epd.display(0, 0, SCREEN_WIDTH, HEADER_HEIGHT);
                epd.waitDisplay();
                drawnState     = BannerState::SENDING;
                headerModified = true;
            }

            if (drawnState == BannerState::SENDING) {
                vTaskDelay(pdMS_TO_TICKS(250));
            }

            if (headerModified) {
                epd.setEpdMode(lgfx::epd_mode_t::epd_quality);
                epd.startWrite();
                drawStandbyHeader(epd);
                epd.endWrite();
                epd.display(0, 0, SCREEN_WIDTH, HEADER_HEIGHT);
                epd.waitDisplay();
                vTaskDelay(pdMS_TO_TICKS(300));
                DBG_PRINTF("Banner restored to standby ALEXA TIMER");
            }
            break;
        }

        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
    }

    xSemaphoreGive(g_bannerDoneSem);
    g_bannerTask = nullptr;
    vTaskDelete(nullptr);
}

}  // namespace

void startStatusBannerAsync() {
    if (g_bannerTask != nullptr) {
        return;
    }
    if (g_bannerMutex == nullptr) {
        g_bannerMutex = xSemaphoreCreateMutex();
    }
    if (g_bannerDoneSem == nullptr) {
        g_bannerDoneSem = xSemaphoreCreateBinary();
    }

    xSemaphoreTake(g_bannerMutex, portMAX_DELAY);
    g_targetState   = BannerState::READY;
    g_sendingPreset = -1;
    xSemaphoreGive(g_bannerMutex);

    xTaskCreatePinnedToCore(bannerWorkerTask,
                            "epd_banner",
                            6144,
                            nullptr,
                            1,
                            &g_bannerTask,
                            0);
}

void setStatusSending(int presetIndex) {
    if (g_bannerMutex == nullptr) {
        return;
    }
    xSemaphoreTake(g_bannerMutex, portMAX_DELAY);
    g_targetState   = BannerState::SENDING;
    g_sendingPreset = presetIndex;
    xSemaphoreGive(g_bannerMutex);

    if (g_bannerTask != nullptr) {
        xTaskNotifyGive(g_bannerTask);
    }
}

void finishStatusBannerAndRestore() {
    if (g_bannerMutex == nullptr || g_bannerDoneSem == nullptr) {
        return;
    }
    xSemaphoreTake(g_bannerMutex, portMAX_DELAY);
    g_targetState = BannerState::RESTORE_AND_EXIT;
    xSemaphoreGive(g_bannerMutex);

    if (g_bannerTask != nullptr) {
        xTaskNotifyGive(g_bannerTask);
    }

    xSemaphoreTake(g_bannerDoneSem, pdMS_TO_TICKS(4000));
}

void drawTimerPresetScreen(uint16_t batteryMv) {
    DBG_PRINTF("Initializing FastEpdPanel (IT8951) for Portrait UI redraw...");

    FastEpdPanel display;
    display.initFullClear();
    display.setRotation(DISPLAY_ROTATION);
    display.setEpdMode(lgfx::epd_mode_t::epd_quality);

    display.startWrite();
    display.fillScreen(COLOR_WHITE);

    // -------------------------------------------------------------------------
    // Header (y: 0..96) & Divider (y: 98..100)
    // -------------------------------------------------------------------------
    drawStandbyHeader(display);
    display.fillRect(GRID_MARGIN_X, 98, SCREEN_WIDTH - GRID_MARGIN_X * 2, 3, COLOR_BLACK);

    // -------------------------------------------------------------------------
    // 6 Timer Preset Cards (2 columns x 3 rows)
    // -------------------------------------------------------------------------
    for (size_t i = 0; i < TIMER_PRESET_COUNT; ++i) {
        const TimerPreset& p = TIMER_PRESETS[i];

        // Subtle drop shadow for tactile e-paper button depth
        display.fillRoundRect(p.x + 5, p.y + 6, p.w, p.h, 22, COLOR_SHADOW);

        // Card background & crisp 3px border
        display.fillRoundRect(p.x, p.y, p.w, p.h, 22, COLOR_WHITE);
        drawThickRoundRect(display, p.x, p.y, p.w, p.h, 22, 3, COLOR_BLACK);

        const int16_t cx = p.x + p.w / 2;
        const int16_t cy = p.y + p.h / 2;

        // Minimalist centered M:SS numeral ("0:30", "0:45", "1:00", "1:30", "3:00", "5:00")
        drawLabelCentered(display, UiLabels::NUM_LABELS[i], cx, cy, COLOR_BLACK);
    }

    // -------------------------------------------------------------------------
    // Footer (y: 896..960)
    // -------------------------------------------------------------------------
    drawLabelCentered(display, UiLabels::LABEL_FOOTER, SCREEN_WIDTH / 2, 922, COLOR_MUTED);

    DBG_PRINTF("Waiting for EPD refresh completion (bat=%u mV)...", batteryMv);
    finishDisplayAndWait(display);
    DBG_PRINTF("UI redraw complete.");
}

void drawLowBatteryWarning(uint16_t batteryMv) {
    DBG_PRINTF("Drawing low-battery warning (%u mV)...", batteryMv);

    FastEpdPanel display;
    display.initFullClear();
    display.setRotation(DISPLAY_ROTATION);
    display.setEpdMode(lgfx::epd_mode_t::epd_quality);

    display.startWrite();
    display.fillScreen(COLOR_WHITE);

    const int16_t boxX = 36;
    const int16_t boxY = 260;
    const int16_t boxW = SCREEN_WIDTH - boxX * 2;
    const int16_t boxH = 420;

    display.fillRoundRect(boxX + 6, boxY + 6, boxW, boxH, 24, COLOR_SHADOW);
    display.fillRoundRect(boxX, boxY, boxW, boxH, 24, COLOR_WHITE);
    drawThickRoundRect(display, boxX, boxY, boxW, boxH, 24, 4, COLOR_BLACK);

    // Battery icon outline
    const int16_t iconW = 110;
    const int16_t iconH = 56;
    const int16_t iconX = (SCREEN_WIDTH - iconW) / 2 - 4;
    const int16_t iconY = boxY + 46;
    drawThickRoundRect(display, iconX, iconY, iconW, iconH, 8, 4, COLOR_BLACK);
    display.fillRect(iconX + iconW, iconY + 16, 10, 24, COLOR_BLACK);
    display.fillRect(iconX + 10, iconY + 10, 16, iconH - 20, COLOR_BLACK);

    drawLabelCentered(display, UiLabels::LABEL_LOWBAT_TITLE, SCREEN_WIDTH / 2, boxY + 162, COLOR_BLACK);
    drawLabelCentered(display, UiLabels::LABEL_LOWBAT_SUB,   SCREEN_WIDTH / 2, boxY + 230, COLOR_BLACK);

    char voltStr[32];
    snprintf(voltStr, sizeof(voltStr), "%.2f V", static_cast<float>(batteryMv) / 1000.0f);
    display.setTextColor(COLOR_BLACK, COLOR_WHITE);
    display.setTextDatum(lgfx::middle_center);
    display.setFont(&fonts::Font4);
    display.setTextSize(2.0f);
    display.drawString(voltStr, SCREEN_WIDTH / 2, boxY + 305);

    drawLabelCentered(display, UiLabels::LABEL_LOWBAT_HINT, SCREEN_WIDTH / 2, boxY + 375, COLOR_MUTED);

    finishDisplayAndWait(display);
    DBG_PRINTF("Low-battery warning rendered.");
}

}  // namespace UiRenderer
