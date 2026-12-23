#include "logger.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>

#include "posix_compat.h"
#include "pyvalue.h"
#include "settings.h"
#include "textfile.h"

namespace neb {

std::string commandOutput(const std::string &command) {
    std::string out;
    FILE *pipe = popen(command.c_str(), "r");
    if (!pipe) return out;
    char buf[512];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, pipe)) > 0) out.append(buf, n);
    pclose(pipe);
    return out;
}

NebLogger::NebLogger() { acquireSystemData(); }

void NebLogger::spill_basic_info() {
    check_usb_status();
    if (write_remote) {
        mount_usb();
        if (usb_status) {
            write_info(remotepath);
            unmount_usb();
        }
    }
    if (write_local) {
        mountFs("rw");
        std::puts("Adding to Local Log");
        write_info(localpath);
        mountFs("ro");
    }
}

void NebLogger::write_info(const std::string &path) {
    std::string ts = getTimeStamp() + " --- ";
    std::ofstream f(path, std::ios::binary | std::ios::app);
    if (!f) {
        std::printf("Could not write log %s\n", path.c_str());
        return;
    }
    for (auto &[key, value] : system_data) f << ts << key << ", " << pyRstrip(value) << "\n";
    f << cpu_data();
}

// We'll log the cpu temp, and the amount of available memory
std::string NebLogger::cpu_data() {
    std::string out;
    try {
        long long milli = std::stoll(textfile::read("/sys/class/thermal/thermal_zone0/temp"));
        char line[64];
        std::snprintf(line, sizeof line, "CPU temp=%.1f'C\n", milli / 1000.0);
        out += line;
    } catch (const std::exception &) {
    }
    out += commandOutput("free -h 2>/dev/null");
    return out;
}

void NebLogger::check_usb_status() {
    usb_status = false;
    std::ifstream f("/etc/mtab");
    std::string line;
    while (std::getline(f, line))
        if (line.find("/mnt/memory") != std::string::npos) usb_status = true;
}

void NebLogger::mount_usb() {
    check_usb_status();
    if (usb_status) {
        std::puts("USB drive is already mounted");
        return;
    }
    mountFs("rw");
    std::puts("Mounting USB Device");
    // Left on: the file loader mounts right after and switches it off.
    std::system("bash /home/alarm/QB_Nebulae_V2/Code/scripts/usb_power.sh on");
    std::system("mount /dev/sda1 /mnt/memory");
    check_usb_status();
    if (usb_status) std::puts("USB drive is now mounted.");
    mountFs("ro");
}

void NebLogger::unmount_usb() {
    check_usb_status();
    if (!usb_status) {
        std::puts("USB drive is not mounted");
        return;
    }
    mountFs("rw");
    std::puts("Unmounting USB Device");
    std::system("umount /dev/sda1");
    check_usb_status();
    if (!usb_status) std::puts("USB drive is now safe to eject.");
    mountFs("ro");
}

void NebLogger::acquireSystemData() {
    try {
        for (auto &line : textfile::lines("/home/alarm/QB_Nebulae_V2/Code/config.txt")) {
            size_t eq = line.find('=');
            if (eq != std::string::npos) {
                std::string value = line.substr(eq + 1);
                value = value.substr(0, value.find('='));
                std::string key = line.substr(0, eq);
                bool found = false;
                for (auto &kv : system_data)
                    if (kv.first == key) {
                        kv.second = value;
                        found = true;
                    }
                if (!found) system_data.emplace_back(key, value);
            } else {
                std::puts("Invalid entry in config.txt:");
                std::puts(line.c_str());
            }
        }
    } catch (const PyError &) {
    }
}

std::string NebLogger::getTimeStamp() {
    std::time_t now = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&now, &utc);
    char buf[64];
    std::strftime(buf, sizeof buf, "%a, %d %b %Y %H: %M:%S +0000", &utc);
    return buf;
}

}  // namespace neb
