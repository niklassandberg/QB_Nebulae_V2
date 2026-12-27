#include "ledlogic.h"

#include <algorithm>

namespace nebio {

int RgbOff(double aColor, double aBrightness) { return 4095 - static_cast<int>(aColor * aBrightness); }
int ButtonOff(double aBrightness) { return static_cast<int>((1.0 - aBrightness) * 4095); }
int ResetDuty(double aBrightness) {
    int d = static_cast<int>((1.0 - aBrightness) * 100);
    return d < 0 ? 0 : (d > 100 ? 100 : d);
}

void HsvToRgb(double aH, double &aR, double &aG, double &aB) {  // s = v = 1, colorsys
    int i = static_cast<int>(aH * 6.0);
    double f = aH * 6.0 - i, q = 1.0 - f, t = f;
    switch (i % 6) {
        case 0: aR = 1; aG = t; aB = 0; break;
        case 1: aR = q; aG = 1; aB = 0; break;
        case 2: aR = 0; aG = 1; aB = t; break;
        case 3: aR = 0; aG = q; aB = 1; break;
        case 4: aR = t; aG = 0; aB = 1; break;
        default: aR = 1; aG = 0; aB = q; break;
    }
}

void PwmRegisters(int aCh, int aV, bool aStagger, uint8_t aOut[4]) {
    // output always high: LED off; always low: fully on
    if (aV >= kLedOff) {
        aOut[0] = 0, aOut[1] = kFullBit, aOut[2] = 0, aOut[3] = 0;
        return;
    }
    if (aV <= 0) {
        aOut[0] = 0, aOut[1] = 0, aOut[2] = 0, aOut[3] = kFullBit;
        return;
    }
    int on = aStagger ? std::min(aCh * 256, kLedOff - aV) : 0;
    int off = on + aV;
    aOut[0] = static_cast<uint8_t>(on & 0xFF);
    aOut[1] = static_cast<uint8_t>((on >> 8) & 0x0F);
    aOut[2] = static_cast<uint8_t>(off & 0xFF);
    aOut[3] = static_cast<uint8_t>((off >> 8) & 0x0F);
}

}  // namespace nebio
