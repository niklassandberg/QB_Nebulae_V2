#include "ledlogic.h"

#include <algorithm>

namespace nebio {

// RGBLed.post_brightness_color + update: 4095 - int(color * brightness)
int rgbOff(double color, double brightness) { return 4095 - static_cast<int>(color * brightness); }
// ButtonLed: int((1.0 - brightness) * 4095)
int buttonOff(double brightness) { return static_cast<int>((1.0 - brightness) * 4095); }
// GPIOLed: ChangeDutyCycle(int((1.0 - brightness) * 100))
int resetDuty(double brightness) {
    int d = static_cast<int>((1.0 - brightness) * 100);
    return d < 0 ? 0 : (d > 100 ? 100 : d);
}

void hsvToRgb(double h, double &r, double &g, double &b) {  // s = v = 1, colorsys
    int i = static_cast<int>(h * 6.0);
    double f = h * 6.0 - i, q = 1.0 - f, t = f;
    switch (i % 6) {
        case 0: r = 1; g = t; b = 0; break;
        case 1: r = q; g = 1; b = 0; break;
        case 2: r = 0; g = 1; b = t; break;
        case 3: r = 0; g = q; b = 1; break;
        case 4: r = t; g = 0; b = 1; break;
        default: r = 1; g = 0; b = q; break;
    }
}

void pwmRegisters(int ch, int v, bool stagger, uint8_t out[4]) {
    // output always high: LED off; always low: fully on
    if (v >= kLedOff) {
        out[0] = 0, out[1] = kFullBit, out[2] = 0, out[3] = 0;
        return;
    }
    if (v <= 0) {
        out[0] = 0, out[1] = 0, out[2] = 0, out[3] = kFullBit;
        return;
    }
    int on = stagger ? std::min(ch * 256, kLedOff - v) : 0;
    int off = on + v;
    out[0] = static_cast<uint8_t>(on & 0xFF);
    out[1] = static_cast<uint8_t>((on >> 8) & 0x0F);
    out[2] = static_cast<uint8_t>(off & 0xFF);
    out[3] = static_cast<uint8_t>((off >> 8) & 0x0F);
}

}  // namespace nebio
