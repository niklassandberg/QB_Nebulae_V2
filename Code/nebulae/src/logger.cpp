#include "logger.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>

#include "posix_compat.h"
#include "textnum.h"
#include "settings.h"
#include "textfile.h"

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
    if (writeRemote) {
        MountUsb();
        if (usbStatus) {
            WriteInfo(remotepath);
            UnmountUsb();
        }
    }
    if (writeLocal) {
        MountFs("rw");
        std::puts("Adding to Local Log");
        WriteInfo(localpath);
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
    for (auto &[key, value] : systemData) f << ts << key << ", " << Rstrip(value) << "\n";
    f << CpuData();
}

// We'll log the cpu temp, and the amount of available memory
std::string NebLogger::CpuData() {
    std::string out;
    try {
        long long milli = std::stoll(textfile::Read("/sys/class/thermal/thermal_zone0/temp"));
        char line[64];
        std::snprintf(line, sizeof line, "CPU temp=%.1f'C\n", milli / 1000.0);
        out += line;
    } catch (const std::exception &) {
    }
    out += CommandOutput("free -h 2>/dev/null");
    return out;
}

void NebLogger::CheckUsbStatus() {
    usbStatus = false;
    std::ifstream f("/etc/mtab");
    std::string line;
    while (std::getline(f, line))
        if (line.find("/mnt/memory") != std::string::npos) usbStatus = true;
}

void NebLogger::MountUsb() {
    CheckUsbStatus();
    if (usbStatus) {
        std::puts("USB drive is already mounted");
        return;
    }
    MountFs("rw");
    std::puts("Mounting USB Device");
    // Left on: the file loader mounts right after and switches it off.
    std::system("bash /home/alarm/QB_Nebulae_V2/Code/scripts/usb_power.sh on");
    std::system("mount /dev/sda1 /mnt/memory");
    CheckUsbStatus();
    if (usbStatus) std::puts("USB drive is now mounted.");
    MountFs("ro");
}

void NebLogger::UnmountUsb() {
    CheckUsbStatus();
    if (!usbStatus) {
        std::puts("USB drive is not mounted");
        return;
    }
    MountFs("rw");
    std::puts("Unmounting USB Device");
    std::system("umount /dev/sda1");
    CheckUsbStatus();
    if (!usbStatus) std::puts("USB drive is now safe to eject.");
    MountFs("ro");
}

void NebLogger::AcquireSystemData() {
    try {
        for (auto &line : textfile::Lines("/home/alarm/QB_Nebulae_V2/Code/config.txt")) {
            size_t eq = line.find('=');
            if (eq != std::string::npos) {
                std::string value = line.substr(eq + 1);
                value = value.substr(0, value.find('='));
                std::string key = line.substr(0, eq);
                bool found = false;
                for (auto &kv : systemData)
                    if (kv.first == key) {
                        kv.second = value;
                        found = true;
                    }
                if (!found) systemData.emplace_back(key, value);
            } else {
                std::puts("Invalid entry in config.txt:");
                std::puts(line.c_str());
            }
        }
    } catch (const PyError &) {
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
