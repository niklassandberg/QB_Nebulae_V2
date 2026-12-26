// logger.py: at every instrument start, config.txt's system data with a time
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

    bool usbStatus = false;
    bool writeLocal = true;  // requires remount
    bool writeRemote = true;
    std::vector<std::pair<std::string, std::string>> systemData;
    std::string localpath = "/home/alarm/QB_Nebulae_V2/Code/log/neb_log.txt";
    std::string remotepath = "/mnt/memory/neb_log.txt";
};

// The output of a shell command (subprocess.run(...).stdout), "" when it
// cannot run.
std::string CommandOutput(const std::string &aCommand);

}  // namespace neb
