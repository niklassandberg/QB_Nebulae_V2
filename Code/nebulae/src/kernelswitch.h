// kernelswitch.py: "kernel,rt|normal|any" in an instrument restarts the Pi
// into that kernel. The switch owns one block at the end of gBootFile:
// [all] / kRtComment / kRtArm64 / kRtLine. gMarker (wanted kernel + boot id)
// stops a restart loop. If the RT kernel does not boot: remove kRtLine from
// nebulae-image.txt on the boot partition. The Pi only.
#pragma once

#include <optional>
#include <string>

#include "classlogger.h"
#include "nebconfig.h"

namespace neb {

namespace kernelswitch {
extern std::string gBootFile;
extern const std::string kRtImage;
extern const std::string kRtLine;
extern const std::string kRtComment;
// else a renamed kernel starts in 32-bit mode and hangs
extern const std::string kRtArm64;
extern std::string gMarker;

bool RunningRt();
bool RtInstalled();
}  // namespace kernelswitch

class KernelSwitch {
public:
    std::string Wanted(const std::string &aInstr, const NebConfig &aConfig);
    // True: the Pi is restarting, the instrument must not start.
    bool SwitchFor(const std::string &aInstr, const NebConfig &aConfig);

private:
    Logger mLog{"KernelSwitch"};
};

}  // namespace neb
