// The Nebulae program: the boot instrument, then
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

#include "util/classlogger.h"
#include "config/configsettings.h"
#include "util/fatal.h"
#include "host/nebio.h"
#include "nebulae.h"
#include "host/pihost.h"
#include "host/real_backends.h"
#ifdef NEB_INJECT
#include "host/inject.h"
#endif

namespace {

// The previous build shows the new one being built. It must not stop
// anything (fatal) or start an engine; settings it cannot read (a newer
// firmware may have changed them) are its defaults.
int Building(const std::string &aProgressFile) {
    neb::Logger log("Nebulae");
    neb::fatal::gEnabled = false;
    auto &settings = neb::TheConfigSettings();
    neb::nebio::LedSetDim(settings.LedDim());
    neb::nebio::LedSetNoPwm(settings.NoPwm());
    neb::nebio::LedSetStagger(settings.LedStagger());
    NLOG(log, neb::INFO, "building: showing %s", aProgressFile.c_str());
    neb::nebio::LedAnimation("compiling", "pulse");
    double shown = 0.0;
    neb::nebio::LedProgress(shown);
    while (true) {
        std::ifstream f(aProgressFile);
        std::string text;
        f >> text;
        if (text == "done") break;
        if (text == "failed") {
            NLOG(log, neb::ERROR, "building: the build failed");
            // Red on the RGB LEDs; the button LEDs dark (an empty bar keeps
            // them from the error animation).
            neb::nebio::LedProgress(0);
            neb::nebio::LedAnimation("error", "pulse");
            std::this_thread::sleep_for(std::chrono::seconds(3));
            break;
        }
        // make's percentage can step back between targets: the bar does not.
        double percent = std::atof(text.c_str());
        if (percent / 100.0 > shown) {
            shown = percent / 100.0;
            neb::nebio::LedProgress(shown);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    neb::nebio::LedProgress(-1);
    neb::nebio::LedAnimationStop();
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
    neb::SetNebioC(&neb::TheRealNebioC());
    if (argc == 3 && std::strcmp(argv[1], "--building") == 0) return Building(argv[2]);
#ifdef NEB_INJECT
    neb::InjectNebioC inject(neb::TheRealNebioC());
    neb::SetNebioC(&inject);
#endif

    neb::fatal::gEnabled = true;
    neb::nebmixer::SetAsound(&neb::TheAlsaAsound());
    neb::PiHost host;
    neb::Nebulae app(host);
    app.StartBank(app.mNewBank, app.mNewInstr);
    while (app.Step()) {
#ifdef NEB_INJECT
        if (auto load = inject.TakeLoad()) app.Load(load->first, load->second);
#endif
    }
    return 0;
}
