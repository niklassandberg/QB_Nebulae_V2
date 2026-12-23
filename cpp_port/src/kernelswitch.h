// kernelswitch.py: "kernel,rt|normal|any" in an instrument restarts the Pi
// into that kernel. The switch owns one block at the end of BOOT_FILE:
// [all] / RT_COMMENT / RT_ARM64 / RT_LINE. MARKER (wanted kernel + boot id)
// stops a restart loop. If the RT kernel does not boot: remove RT_LINE from
// nebulae-image.txt on the boot partition. The Pi only.
#pragma once

#include <optional>
#include <string>

#include "classlogger.h"
#include "nebconfig.h"

namespace neb {

namespace kernelswitch {
extern std::string BOOT_FILE;
extern const std::string RT_IMAGE;
extern const std::string RT_LINE;
extern const std::string RT_COMMENT;
// else a renamed kernel starts in 32-bit mode and hangs
extern const std::string RT_ARM64;
extern std::string MARKER;

bool runningRt();
bool rtInstalled();
}  // namespace kernelswitch

class KernelSwitch {
public:
    std::string wanted(const std::string &instr, const NebConfig &config);
    // True: the Pi is restarting, the instrument must not start.
    bool switchFor(const std::string &instr, const NebConfig &config);

private:
    Logger log_{"KernelSwitch"};
};

}  // namespace neb
