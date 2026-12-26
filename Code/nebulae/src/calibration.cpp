#include "calibration.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>

#include "classlogger.h"
#include "control.h"
#include "controlhandler.h"
#include "inputs.h"
#include "nebio.h"
#include "settings.h"
#include "textfile.h"
#include "textnum.h"

namespace neb {

static Logger &CalLog() {
    static Logger sLog("Calibration");
    return sLog;
}

void CalibrationCollector::Collect(const std::string &aPath) {
    ControlHandler ch(nullptr, 0, nullptr, "a_granularlooper", "instr", env);
    ch.UpdateAll();
    const int numSamps = 4096;
    const char *const names[] = {"start", "size", "density", "overlap", "blend", "window", "speed", "pitch"};
    std::map<std::string, double> avgs;
    for (int i = 0; i < numSamps; ++i) {
        ch.UpdateAll();
        for (auto *name : names) avgs[name] += *ch.channelByName.at(name)->GetRawCvValue();
    }
    if (!mountfs.empty()) std::system((mountfs + " rw").c_str());
    std::string text, err;
    for (auto *name : names) text += std::string(name) + "," + NumText(avgs[name] / numSamps) + ",\n";
    if (!textfile::WriteAtomic(aPath, text, err)) NLOG(CalLog(), ERROR, "Could not write %s: %s", aPath.c_str(), err.c_str());
    if (!mountfs.empty()) std::system((mountfs + " ro").c_str());
}

namespace {

// The boot animation of startup.sh.
void KillBootLeds() {
    std::system("pkill -1 -x bootleds");
}

}  // namespace

void CheckCalibration(const std::string &aArg) {
    Switch pitch_click(22);
    pitch_click.Update();
    bool held = pitch_click.State();
    if (held || aArg == "force" || aArg == "only") {
        KillBootLeds();
        std::puts("Launching LED program");
        nebio::led_animation("calibration", "cycle");
        std::puts("Calibration commencing");
        CalibrationCollector().Collect(gCalibrationPath);
    }
    if (aArg == "only") {
        std::puts("Calibration done, settings kept");
    } else if (held || aArg == "force") {
        // Clear out settings and factory reset
        MountFs("rw");
        for (const char *file : {"bootinstr.txt", "nebsettings.txt", "buffer_cnt.txt"})
            std::remove((std::string("/home/alarm/QB_Nebulae_V2/Code/config/") + file).c_str());
        MountFs("ro");
    } else {
        std::puts("Skipping Calibration");
    }
    nebio::led_animation_stop();
    KillBootLeds();
}

}  // namespace neb
