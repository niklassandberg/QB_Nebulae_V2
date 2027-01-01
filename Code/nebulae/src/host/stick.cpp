#include "host/stick.h"

#include <sys/mount.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace neb::stick {

namespace fs = std::filesystem;

namespace {
const char *kBlock = "/sys/block";
const char *kUsbController = "/sys/bus/pci/drivers/xhci_hcd/0000:01:00.0";
const std::string kUsbPower = "bash /home/alarm/QB_Nebulae_V2/Code/scripts/usb_power.sh";

// The device mounted at aDir as /proc/mounts has it; empty: nothing there.
std::string MountedAt(const std::string &aDir) {
    std::ifstream f("/proc/mounts");
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string source, target;
        if (in >> source >> target && target == aDir) return source;
    }
    return "";
}
}  // namespace

std::optional<std::string> Device() {
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(kBlock, ec)) {
        std::string name = entry.path().filename().string();
        if (name.rfind("sd", 0) != 0) continue;
        if (fs::canonical(entry.path(), ec).string().find("/usb") == std::string::npos) continue;
        std::string part = "/dev/" + name + "1";
        return fs::exists(part, ec) ? part : "/dev/" + name;
    }
    return std::nullopt;
}

void PowerOn() {
    std::error_code ec;
    if (!fs::exists(kUsbController, ec)) std::system((kUsbPower + " on").c_str());
}

bool Mount(const std::string &aDir) {
    std::optional<std::string> device = Device();
    std::string mounted = MountedAt(aDir);
    if (!mounted.empty()) {
        if (device && mounted == *device) return true;
        umount2(aDir.c_str(), MNT_DETACH);
    }
    if (!device) return false;
    // mount(8), not mount(2): it finds the stick's file system.
    std::system(("mount " + *device + " " + aDir).c_str());
    return MountedAt(aDir) == *device;
}

void Umount(const std::string &aDir) {
    if (MountedAt(aDir).empty()) return;
    if (umount2(aDir.c_str(), 0) != 0) umount2(aDir.c_str(), MNT_DETACH);
}

}  // namespace neb::stick
