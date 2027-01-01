#include "util/logger.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>

#include "config/settings.h"
#include "host/posix_compat.h"
#include "util/textfile.h"
#include "util/textnum.h"

namespace neb {

std::string CommandOutput(const std::string &aCommand) {
    std::string out;
    FILE *pipe = popen(aCommand.c_str(), "r");
    if (!pipe) return out;
    char buf[512];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, pipe)) > 0) out.append(buf, n);
    pclose(pipe);
    return out;
}

NebLogger::NebLogger() { AcquireSystemData(); }

void NebLogger::SpillBasicInfo() {
    CheckUsbStatus();
    if (mWriteRemote) {
        MountUsb();
        if (mUsbStatus) {
            WriteInfo(mRemotepath);
            UnmountUsb();
        }
    }
    if (mWriteLocal) {
        MountFs("rw");
        std::puts("Adding to Local Log");
        WriteInfo(mLocalpath);
        MountFs("ro");
    }
}

void NebLogger::WriteInfo(const std::string &aPath) {
    std::string ts = GetTimeStamp() + " --- ";
    std::ofstream f(aPath, std::ios::binary | std::ios::app);
    if (!f) {
        std::printf("Could not write log %s\n", aPath.c_str());
        return;
    }
    for (auto &[key, value] : mSystemData) f << ts << key << ", " << Rstrip(value) << "\n";
    f << CpuData();
}

// We'll log the cpu temp, and the amount of available memory
std::string NebLogger::CpuData() {
    std::string out;
    auto temp = textfile::Read("/sys/class/thermal/thermal_zone0/temp");
    if (auto milli = temp ? ParseInt(Strip(*temp)) : std::nullopt) {
        char line[64];
        std::snprintf(line, sizeof line, "CPU temp=%.1f'C\n", *milli / 1000.0);
        out += line;
    }
    out += CommandOutput("free -h 2>/dev/null");
    return out;
}

void NebLogger::CheckUsbStatus() {
    mUsbStatus = false;
    std::ifstream f("/etc/mtab");
    std::string line;
    while (std::getline(f, line))
        if (line.find("/mnt/memory") != std::string::npos) mUsbStatus = true;
}

void NebLogger::MountUsb() {
    CheckUsbStatus();
    if (mUsbStatus) {
        std::puts("USB drive is already mounted");
        return;
    }
    MountFs("rw");
    std::puts("Mounting USB Device");
    // Left on: the file loader mounts right after and switches it off.
    std::system("bash /home/alarm/QB_Nebulae_V2/Code/scripts/usb_power.sh on");
    std::system("bash /home/alarm/QB_Nebulae_V2/Code/scripts/stick.sh mount");
    CheckUsbStatus();
    if (mUsbStatus) std::puts("USB drive is now mounted.");
    MountFs("ro");
}

void NebLogger::UnmountUsb() {
    CheckUsbStatus();
    if (!mUsbStatus) {
        std::puts("USB drive is not mounted");
        return;
    }
    MountFs("rw");
    std::puts("Unmounting USB Device");
    std::system("bash /home/alarm/QB_Nebulae_V2/Code/scripts/stick.sh umount");
    CheckUsbStatus();
    if (!mUsbStatus) std::puts("USB drive is now safe to eject.");
    MountFs("ro");
}

void NebLogger::AcquireSystemData() {
    auto lines = textfile::Lines("/home/alarm/QB_Nebulae_V2/Code/config.txt");
    if (!lines) return;
    for (auto &line : *lines) {
        size_t eq = line.find('=');
        if (eq != std::string::npos) {
            std::string value = line.substr(eq + 1);
            value = value.substr(0, value.find('='));
            std::string key = line.substr(0, eq);
            bool found = false;
            for (auto &kv : mSystemData)
                if (kv.first == key) {
                    kv.second = value;
                    found = true;
                }
            if (!found) mSystemData.emplace_back(key, value);
        } else {
            std::puts("Invalid entry in config.txt:");
            std::puts(line.c_str());
        }
    }
}

std::string NebLogger::GetTimeStamp() {
    std::time_t now = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&now, &utc);
    char buf[64];
    std::strftime(buf, sizeof buf, "%a, %d %b %Y %H: %M:%S +0000", &utc);
    return buf;
}

}  // namespace neb
