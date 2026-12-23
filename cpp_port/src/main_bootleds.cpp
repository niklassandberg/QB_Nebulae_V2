// bootleds.py: an LED animation until the program is stopped (pkill -1 -x
// bootleds). Usage: bootleds <booting|loading|loadingusb|updating|error|
// calibration|wifi|compiling> [cycle|pulse|rainbow]
#include <fcntl.h>
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>

#include "nebio.h"
#include "real_backends.h"

namespace {

using neb::nebio::Color;

Color blendColor(const Color &a, const Color &b, double amount) {
    return {a.red() * (1.0 - amount) + b.red() * amount, a.green() * (1.0 - amount) + b.green() * amount,
            a.blue() * (1.0 - amount) + b.blue() * amount};
}

// colorsys.hsv_to_rgb(h, 1.0, 1.0)
Color hue(double h) {
    double rgb[3];
    for (int k = 0; k < 3; ++k) {
        double x = std::fabs(std::fmod(h * 6.0 + 4.0 - 2.0 * k, 6.0) - 3.0) - 1.0;
        rgb[k] = x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x);
    }
    return {static_cast<double>(static_cast<int>(rgb[0] * 4095)),
            static_cast<double>(static_cast<int>(rgb[1] * 4095)),
            static_cast<double>(static_cast<int>(rgb[2] * 4095))};
}

double nowSeconds() {
    using namespace std::chrono;
    return duration<double>(system_clock::now().time_since_epoch()).count();
}

void usage() {
    std::puts("No argument present, defaulting to white");
    std::puts("use any of the following arguments:");
    for (const char *a : {"booting (default)", "loading", "updating", "error", "calibration", "compiling"})
        std::puts(a);
    std::puts("You can add a second argument to control if the LEDs will cycle or pulse:");
    std::puts("pulse");
    std::puts("cycle (default)");
    std::puts("Example");
    std::puts("sudo bootleds loading pulse");
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        usage();
        return 0;
    }
    const Color white{4095, 4095, 4095}, red{4095, 0, 0}, yellow{4095, 3395, 0}, blue{0, 0, 4095},
        green{0, 4095, 0}, purple{511, 0, 4095}, magenta{4095, 0, 2600};
    std::string arg = argv[1];
    Color tempc;
    if (arg == "booting") {
        tempc = white;
    } else if (arg == "loading") {
        tempc = blue;
    } else if (arg == "loadingusb") {
        tempc = blendColor(blue, green, 0.5);
    } else if (arg == "updating") {
        tempc = green;
    } else if (arg == "error") {
        tempc = red;
    } else if (arg == "calibration") {
        tempc = yellow;
    } else if (arg == "wifi") {
        tempc = purple;
    } else if (arg == "compiling") {
        // nebio (C++) being built
        tempc = magenta;
    } else {
        std::puts("Unknown LED option");
        tempc = Color{4095, 0, 1024};
    }
    std::string behavior = argc > 2 && std::string(argv[2]) == "pulse"     ? "pulse"
                           : argc > 2 && std::string(argv[2]) == "rainbow" ? "rainbow"
                                                                           : "cycle";

    // Started early at boot: the I2C bus of the LED chip may not be there yet.
    for (int i = 0; i < 50; ++i) {
        int fd = open("/dev/i2c-1", O_RDWR);
        if (fd >= 0) {
            close(fd);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    neb::setNebioC(&neb::realNebioC());
    neb::nebio::LedDriver ledDriver;
    const double dur = 1000.0;
    while (true) {
        double seconds = nowSeconds();
        long long now = std::llround(seconds * 1000.0);
        double bright[5];
        for (int i = 0; i < 5; ++i) {
            double temptime = now + i * (dur / 5);
            if (behavior == "pulse") {
                // all LEDs breathe together, once per 1.5 s
                bright[i] = 0.5 - 0.5 * std::cos(2.0 * M_PI * (now % 1500) / 1500.0);
            } else {
                if (behavior == "rainbow") tempc = hue(std::fmod(seconds * 2.13, 1.0));
                bright[i] = std::fabs(std::fmod(temptime, dur) / (dur / 2) - 1.0);
            }
        }
        ledDriver.update();
        ledDriver.set_rgb("speed_neg", tempc.red(), tempc.green(), tempc.blue(), bright[4]);
        ledDriver.set_rgb("speed_pos", tempc.red(), tempc.green(), tempc.blue(), bright[3]);
        ledDriver.set_rgb("pitch_neg", tempc.red(), tempc.green(), tempc.blue(), bright[2]);
        ledDriver.set_rgb("pitch_pos", tempc.red(), tempc.green(), tempc.blue(), bright[1]);
        ledDriver.set_button_led("record", bright[0]);
        ledDriver.set_button_led("next", bright[1]);
        ledDriver.set_button_led("source", bright[2]);
        ledDriver.set_button_led("reset", bright[3]);
        ledDriver.set_button_led("freeze", bright[4]);
        // Python's loop is slow enough to be the frame rate; C++ would
        // rewrite the LEDs thousands of times a second. The brightness comes
        // from the clock, so the speed of the animation stays the same.
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
