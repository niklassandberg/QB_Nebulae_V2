// The Nebulae program (nebulae.py's last lines): the boot instrument, then
// the main loop until Csound ends without a reload.
//   nebulae                      Nebulae
//   nebulae --building <file>    while startup.sh builds a new Nebulae: no
//                                engine, the build's progress (<file>: 0-100,
//                                "done" or "failed") as a bar on the button LEDs
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>

#include "classlogger.h"
#include "configsettings.h"
#include "fatal.h"
#include "nebio.h"
#include "nebulae.h"
#include "pihost.h"
#include "real_backends.h"

namespace {

// The previous build shows the new one being built. It must not stop
// anything (fatal) or start an engine, and it steps aside when it cannot read
// the settings (a newer firmware may have changed them): the build goes on.
int Building(const std::string &aProgressFile) {
    neb::Logger log("Nebulae");
    neb::fatal::gEnabled = false;
    try {
        auto &settings = neb::TheConfigSettings();
        neb::nebio::led_set_dim(settings.LedDim());
        neb::nebio::led_set_no_pwm(settings.NoPwm());
        neb::nebio::led_set_stagger(settings.LedStagger());
    } catch (const std::exception &e) {
        NLOG(log, neb::WARNING, "building: cannot read the settings (%s): no build LEDs", e.what());
        return 0;
    }
    NLOG(log, neb::INFO, "building: showing %s", aProgressFile.c_str());
    neb::nebio::led_animation("compiling", "pulse");
    double shown = 0.0;
    neb::nebio::led_progress(shown);
    while (true) {
        std::ifstream f(aProgressFile);
        std::string text;
        f >> text;
        if (text == "done") break;
        if (text == "failed") {
            NLOG(log, neb::ERROR, "building: the build failed");
            // Red on the RGB LEDs; the button LEDs dark (an empty bar keeps
            // them from the error animation).
            neb::nebio::led_progress(0);
            neb::nebio::led_animation("error", "pulse");
            std::this_thread::sleep_for(std::chrono::seconds(3));
            break;
        }
        // make's percentage can step back between targets: the bar does not.
        double percent = std::atof(text.c_str());
        if (percent / 100.0 > shown) {
            shown = percent / 100.0;
            neb::nebio::led_progress(shown);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    neb::nebio::led_progress(-1);
    neb::nebio::led_animation_stop();
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
    neb::SetNebioC(&neb::TheRealNebioC());
    if (argc == 3 && std::strcmp(argv[1], "--building") == 0) return Building(argv[2]);

    neb::fatal::gEnabled = true;
    neb::nebmixer::SetAsound(&neb::TheAlsaAsound());
    neb::Logger log("Nebulae");
    try {
        neb::PiHost host;
        neb::Nebulae app(host);
        app.StartBank(app.newBank, app.newInstr);
        while (app.Step()) {
        }
    } catch (const std::exception &e) {
        NLOG(log, neb::CRITICAL, "Unhandled error in main execution: %s", e.what());
        return 1;
    }
    return 0;
}
