#include "calibration.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>

#include "control.h"
#include "controlhandler.h"
#include "inputs.h"
#include "nebio.h"
#include "pyvalue.h"
#include "settings.h"

namespace neb {

void CalibrationCollector::collect(const std::string &path) {
    ControlHandler ch(nullptr, I(0), nullptr, "a_granularlooper", "instr", env);
    ch.updateAll();
    const int numSamps = 4096;
    const char *const names[] = {"start", "size", "density", "overlap", "blend", "window", "speed", "pitch"};
    std::map<std::string, double> avgs;
    for (int i = 0; i < numSamps; ++i) {
        ch.updateAll();
        for (auto *name : names) avgs[name] += ch.channeldict.at(name)->getRawCVValue().number();
    }
    if (!mountfs.empty()) std::system((mountfs + " rw").c_str());
    {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        for (auto *name : names) f << name << "," << pyRepr(avgs[name] / numSamps) << ",\n";
    }
    if (!mountfs.empty()) std::system((mountfs + " ro").c_str());
}

namespace {

// The boot animation of startup.sh, Python's or the C++ one.
void killBootLeds() {
    std::system("pkill -1 -f /home/alarm/QB_Nebulae_V2/Code/nebulae/bootleds.py");
    std::system("pkill -1 -x bootleds");
}

}  // namespace

void checkCalibration(const std::string &arg) {
    Switch pitch_click(22);
    pitch_click.update();
    bool held = pitch_click.state();
    if (held || arg == "force" || arg == "only") {
        killBootLeds();
        std::puts("Launching LED program");
        nebio::led_animation("calibration", "cycle");
        std::puts("Calibration commencing");
        CalibrationCollector().collect(calibrationPath);
    }
    if (arg == "only") {
        std::puts("Calibration done, settings kept");
    } else if (held || arg == "force") {
        // Clear out settings and factory reset
        mountFs("rw");
        for (const char *file : {"bootinstr.txt", "nebsettings.txt", "buffer_cnt.txt"})
            std::remove((std::string("/home/alarm/QB_Nebulae_V2/Code/config/") + file).c_str());
        mountFs("ro");
    } else {
        std::puts("Skipping Calibration");
    }
    nebio::led_animation_stop();
    killBootLeds();
}

}  // namespace neb
