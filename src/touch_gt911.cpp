#include "touch_gt911.h"

#include <Wire.h>

#include "config.h"

namespace TouchGT911 {

namespace {

constexpr uint8_t GT911_ADDR_PRIMARY   = 0x5D;
constexpr uint8_t GT911_ADDR_SECONDARY = 0x14;
constexpr uint16_t REG_STATUS          = 0x814E;
constexpr uint16_t REG_POINT1          = 0x814F;
constexpr uint32_t I2C_FREQ_HZ         = 400000;
constexpr uint32_t PROBE_TIMEOUT_MS    = 350;

uint8_t g_addr   = 0;
bool    g_inited = false;

bool writeReg8(uint8_t addr, uint16_t reg, uint8_t val) {
    Wire.beginTransmission(addr);
    Wire.write(static_cast<uint8_t>(reg >> 8));
    Wire.write(static_cast<uint8_t>(reg & 0xFF));
    Wire.write(val);
    return (Wire.endTransmission(true) == 0);
}

bool readRegs(uint8_t addr, uint16_t reg, uint8_t* buf, size_t len) {
    Wire.beginTransmission(addr);
    Wire.write(static_cast<uint8_t>(reg >> 8));
    Wire.write(static_cast<uint8_t>(reg & 0xFF));
    if (Wire.endTransmission(false) != 0) {
        return false;
    }

    const size_t received = Wire.requestFrom(static_cast<int>(addr), static_cast<int>(len), 1);
    if (received != len) {
        return false;
    }

    for (size_t i = 0; i < len; ++i) {
        buf[i] = static_cast<uint8_t>(Wire.read());
    }
    return true;
}

bool probeAddress(uint8_t addr) {
    return writeReg8(addr, REG_STATUS, 0x00);
}

void mapRawToPortrait(int16_t rawX, int16_t rawY, int16_t& outX, int16_t& outY) {
    // Verified against M5GFX (board_M5Paper):
    //   panel.offset_rotation = 3, touch.offset_rotation = 1
    //   With DISPLAY_ROTATION = 0 -> effective touch rotation r = (0 + 3 + 1) & 3 = 0 (identity)
    //   With DISPLAY_ROTATION = 2 -> effective touch rotation r = (2 + 3 + 1) & 3 = 2 (180 deg)
    if (DISPLAY_ROTATION == 2) {
        outX = (SCREEN_WIDTH - 1) - rawX;
        outY = (SCREEN_HEIGHT - 1) - rawY;
    } else {
        outX = rawX;
        outY = rawY;
    }
}

}  // namespace

bool begin() {
    pinMode(PIN_TOUCH_INT, INPUT);
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ_HZ);

    // GT911 may still be finishing power-on self-calibration right after GPIO 2 latches
    const uint32_t startMs = millis();
    while ((millis() - startMs) < PROBE_TIMEOUT_MS) {
        if (probeAddress(GT911_ADDR_PRIMARY)) {
            g_addr   = GT911_ADDR_PRIMARY;
            g_inited = true;
            DBG_PRINTF("GT911 ready at I2C 0x%02X", g_addr);
            return true;
        }
        if (probeAddress(GT911_ADDR_SECONDARY)) {
            g_addr   = GT911_ADDR_SECONDARY;
            g_inited = true;
            DBG_PRINTF("GT911 ready at I2C 0x%02X", g_addr);
            return true;
        }
        delay(5);
    }

    DBG_PRINTF("GT911 not detected on I2C (0x5D / 0x14)");
    g_inited = false;
    return false;
}

void clearStatus() {
    if (!g_inited) {
        return;
    }
    writeReg8(g_addr, REG_STATUS, 0x00);
}

bool readTouch(TouchPoint& out) {
    if (!g_inited) {
        return false;
    }

    uint8_t status = 0;
    if (!readRegs(g_addr, REG_STATUS, &status, 1)) {
        return false;
    }

    // Bit 7 indicates new coordinate data is ready in buffer
    if ((status & 0x80) == 0) {
        return false;
    }

    const uint8_t points = status & 0x0F;
    bool valid           = false;

    if (points > 0 && points <= 5) {
        // Point 1 layout starting at 0x814F: [track_id, x_lo, x_hi, y_lo, y_hi, size_lo, size_hi, reserved]
        uint8_t data[8] = {0};
        if (readRegs(g_addr, REG_POINT1, data, sizeof(data))) {
            const int16_t rawX = static_cast<int16_t>(data[1] | (static_cast<uint16_t>(data[2]) << 8));
            const int16_t rawY = static_cast<int16_t>(data[3] | (static_cast<uint16_t>(data[4]) << 8));

            if (rawX >= 0 && rawX < SCREEN_WIDTH && rawY >= 0 && rawY < SCREEN_HEIGHT) {
                out.raw_x = rawX;
                out.raw_y = rawY;
                mapRawToPortrait(rawX, rawY, out.x, out.y);
                valid = true;
            }
        }
    }

    // Always clear status register so GT911 updates with fresh samples
    writeReg8(g_addr, REG_STATUS, 0x00);
    return valid;
}

}  // namespace TouchGT911
