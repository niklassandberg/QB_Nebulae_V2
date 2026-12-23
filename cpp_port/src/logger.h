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

    void spill_basic_info();
    void write_info(const std::string &path);
    std::string cpu_data();
    void check_usb_status();
    void mount_usb();
    void unmount_usb();
    void acquireSystemData();
    std::string getTimeStamp();

    bool usb_status = false;
    bool write_local = true;  // requires remount
    bool write_remote = true;
    std::vector<std::pair<std::string, std::string>> system_data;
    std::string localpath = "/home/alarm/QB_Nebulae_V2/Code/log/neb_log.txt";
    std::string remotepath = "/mnt/memory/neb_log.txt";
};

// The output of a shell command (subprocess.run(...).stdout), "" when it
// cannot run.
std::string commandOutput(const std::string &command);

}  // namespace neb
