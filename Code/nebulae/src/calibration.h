// calibration_collector.py and check_calibration.py: the CV inputs averaged
// with nothing plugged in, the offsets control.py subtracts.
#pragma once

#include <string>

#include "controlhandler.h"

namespace neb {

class CalibrationCollector {
public:
    // path: calibration_data.txt (control.h calibrationPath on the Pi).
    void collect(const std::string &path);
    // Run around the write, as calibration_collector.py does; empty: nothing.
    std::string mountfs = "sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh";
    // The control handler's settings folder (the Pi's by default).
    HandlerEnv env;
};

// check_calibration.py: arg "force" (calibrate + factory reset), "only"
// (calibrate, keep the settings) or empty (calibrate + reset only while the
// pitch encoder is held at boot).
void checkCalibration(const std::string &arg);

}  // namespace neb
