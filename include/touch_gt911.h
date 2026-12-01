#pragma once

#include <Arduino.h>

namespace TouchGT911 {

struct TouchPoint {
    int16_t x;       // Logical portrait X (0..539) matching M5GFX rotation 0
    int16_t y;       // Logical portrait Y (0..959) matching M5GFX rotation 0
    int16_t raw_x;   // Raw GT911 X coordinate
    int16_t raw_y;   // Raw GT911 Y coordinate
};

// Initialize I2C (GPIO 21/22 @ 400kHz) and probe GT911 (0x5D, fallback 0x14)
// WITHOUT initializing or powering IT8951 E-Paper controller.
bool begin();

// Poll GT911 for a new touch coordinate (non-blocking).
// Returns true and fills `out` when at least one finger is detected.
bool readTouch(TouchPoint& out);

// Clear any pending GT911 status buffer flag (register 0x814E = 0).
void clearStatus();

}  // namespace TouchGT911
