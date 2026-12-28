// At every instrument start, config.txt's system data with a time
// stamp, the CPU temperature and free memory, into a log on the Pi and on the
// stick.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace neb {

class NebLogger {
public:
    NebLogger();

    void SpillBasicInfo();
    void WriteInfo(const std::string &aPath);
    std::string CpuData();
    void CheckUsbStatus();
    void MountUsb();
    void UnmountUsb();
    void AcquireSystemData();
    std::string GetTimeStamp();

    bool mUsbStatus = false;
    bool mWriteLocal = true;  // requires remount
    bool mWriteRemote = true;
    std::vector<std::pair<std::string, std::string>> mSystemData;
    std::string mLocalpath = "/home/alarm/QB_Nebulae_V2/Code/log/neb_log.txt";
    std::string mRemotepath = "/mnt/memory/neb_log.txt";
};

// The output of a shell command (subprocess.run(...).stdout), "" when it
// cannot run.
std::string CommandOutput(const std::string &aCommand);

}  // namespace neb
