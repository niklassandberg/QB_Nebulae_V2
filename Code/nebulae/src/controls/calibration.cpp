#include "controls/calibration.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>

#include "config/settings.h"
#include "controls/control.h"
#include "controls/controlhandler.h"
#include "controls/inputs.h"
#include "host/nebio.h"
#include "util/classlogger.h"
#include "util/textfile.h"
#include "util/textnum.h"

namespace neb {

static Logger &CalLog() {
    static Logger sLog("Calibration");
    return sLog;
}

void CalibrationCollector::Collect(const std::string &aPath) {
    ControlHandler ch(nullptr, 0, nullptr, "a_granularlooper", "instr", mEnv);
    ch.UpdateAll();
    const int numSamps = 4096;
    const char *const names[] = {"start", "size", "density", "overlap", "blend", "window", "speed", "pitch"};
    std::map<std::string, double> avgs;
    for (int i = 0; i < numSamps; ++i) {
        ch.UpdateAll();
        for (auto *name : names) avgs[name] += *ch.mChannelByName.at(name)->GetRawCvValue();
    }
    if (!mMountfs.empty()) std::system((mMountfs + " rw").c_str());
    std::string text, err;
    for (auto *name : names) text += std::string(name) + "," + NumText(avgs[name] / numSamps) + ",\n";
    if (!textfile::WriteAtomic(aPath, text, err)) NLOG(CalLog(), ERROR, "Could not write %s: %s", aPath.c_str(), err.c_str());
    if (!mMountfs.empty()) std::system((mMountfs + " ro").c_str());
}

namespace {

// The boot animation of startup.sh.
void KillBootLeds() {
    std::system("pkill -1 -x bootleds");
}

}  // namespace

void CheckCalibration(const std::string &aArg) {
    Switch pitchClick(22);
    pitchClick.Update();
    bool held = pitchClick.State();
    if (held || aArg == "force" || aArg == "only") {
        KillBootLeds();
        std::puts("Launching LED program");
        nebio::LedAnimation("calibration", "cycle");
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
    nebio::LedAnimationStop();
    KillBootLeds();
}

}  // namespace neb
