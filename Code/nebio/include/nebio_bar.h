/* The button LEDs as a bar or a point (nebio_led_progress, nebio_led_point):
 * also used by the instrument tester, so both show the same. */
#ifndef NEBIO_BAR_H
#define NEBIO_BAR_H

#include <cmath>

/* The button LED at panel position pos (record 0, file 1, source 2, reset 3,
 * freeze 4), 0..1. spread < 0: a progress bar at value 0..1. Else a point at
 * value (0 = record, 1 = freeze) fading over 1 + 2 * spread LEDs each side:
 * spread 0 fades only between the two nearest LEDs, 0.5 lights the
 * neighbours half. */
inline double NebioBarBrightness(double aValue, double aSpread, int aPos) {
    double b;
    if (aSpread < 0)
        b = aValue * 5.0 - aPos;
    else
        b = 1.0 - std::fabs(aValue * 4.0 - aPos) / (1.0 + 2.0 * aSpread);
    return b < 0 ? 0 : (b > 1 ? 1 : b);
}

#endif
