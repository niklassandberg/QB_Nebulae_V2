// The CV inputs averaged with nothing plugged in: the offsets the controls
// subtract (calibration_data.txt).
#pragma once

#include <string>

#include "controls/controlhandler.h"

namespace neb {

class CalibrationCollector {
public:
    // path: calibration_data.txt (control.h gCalibrationPath on the Pi).
    void Collect(const std::string &aPath);
    // Run around the write; empty: nothing.
    std::string mMountfs = "sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh";
    // The control handler's settings folder (the Pi's by default).
    HandlerEnv mEnv;
};

// check_calibration: arg "force" (calibrate + factory reset), "only"
// (calibrate, keep the settings) or empty (calibrate + reset only while the
// pitch encoder is held at boot).
void CheckCalibration(const std::string &aArg);

}  // namespace neb
