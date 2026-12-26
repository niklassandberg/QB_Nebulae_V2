// The LED values without hardware: brightness to PCA9685 counts and the reset
// LED's duty, the PCA9685 registers of a channel, the rainbow's colours.
// Tested on any computer (Code/nebio/tests).
#pragma once

#include <cstdint>

namespace nebio {

constexpr int kLedOff = 4095;       // LEDs are active low
constexpr uint8_t kFullBit = 0x10;  // bit 4 of LEDn_ON_H / LEDn_OFF_H

int rgbOff(double color, double brightness);
int buttonOff(double brightness);
int resetDuty(double brightness);
void hsvToRgb(double h, double &r, double &g, double &b);

// LEDn_ON_L, ON_H, OFF_L, OFF_H of channel ch for the off count v. Staggered,
// each channel's pulse starts at its own time, so they do not all switch at
// once; the pulse always ends inside the PWM cycle (a pulse wrapped past the
// cycle's end shows fully on).
void pwmRegisters(int ch, int v, bool stagger, uint8_t out[4]);

}  // namespace nebio
