#include "kernelswitch.h"

#include <fcntl.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#include "textnum.h"
#include "settings.h"
#include "textfile.h"

namespace neb {

namespace fs = std::filesystem;

namespace kernelswitch {

std::string gBootFile = "/boot/nebulae-image.txt";
const std::string kRtImage = "kernel8-nebulae-rt.img";
const std::string kRtLine = "kernel=" + kRtImage;
const std::string kRtComment = "# real-time kernel, set and removed by Nebulae (kernelswitch.py)";
const std::string kRtArm64 = "arm_64bit=1";
std::string gMarker = "/home/alarm/QB_Nebulae_V2/Code/config/kernel_switch.txt";

namespace {

utsname Uname() {
    utsname u{};
    ::uname(&u);
    return u;
}

std::string BootId() {
    try {
        return Strip(textfile::Read("/proc/sys/kernel/random/boot_id"));
    } catch (const PyError &) {
        return "";
    }
}

// (target, boot_id)
std::pair<std::optional<std::string>, std::optional<std::string>> ReadMarker() {
    std::optional<std::string> target, boot;
    try {
        for (auto &line : textfile::Lines(gMarker)) {
            size_t comma = line.find(',');
            if (comma == std::string::npos) continue;
            std::string key = Strip(line).substr(0, comma), value = Strip(line).substr(comma + 1);
            if (key == "target") target = value;
            if (key == "boot_id") boot = value;
        }
    } catch (const PyError &) {
        return {std::nullopt, std::nullopt};
    }
    return {target, boot};
}

void FsyncPath(const std::string &aPath, int aFlags) {
    int fd = ::open(aPath.c_str(), aFlags);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
}

void SafeWrite(const std::string &aPath, const std::string &aText) {
    std::string err;
    if (!textfile::WriteAtomic(aPath, aText, err)) throw PyError("OSError", "cannot write " + aPath + ": " + err);
}

void WriteMarker(const std::optional<std::string> &aTarget) {
    MountFs("rw");
    try {
        if (!aTarget) {
            std::error_code ec;
            fs::remove(gMarker, ec);
        } else {
            SafeWrite(gMarker, "target," + *aTarget + "\nboot_id," + BootId() + "\n");
        }
    } catch (...) {
        MountFs("ro");
        throw;
    }
    MountFs("ro");
}

void SetBootLine(bool aRt) {
    std::vector<std::string> lines;
    try {
        std::string text = textfile::Read(gBootFile);
        size_t pos = 0;
        while (pos < text.size()) {
            size_t end = text.find_first_of("\r\n", pos);
            if (end == std::string::npos) end = text.size();
            lines.push_back(text.substr(pos, end - pos));
            pos = end;
            if (pos < text.size() && text[pos] == '\r') ++pos;
            if (pos < text.size() && text[pos] == '\n') ++pos;
        }
    } catch (const PyError &e) {
        if (e.type != "FileNotFoundError") throw;
    }
    std::vector<std::string> kept;
    size_t i = 0;
    while (i < lines.size()) {
        std::string line = Strip(lines[i]);
        ++i;
        if (line == kRtComment) {
            if (!kept.empty() && Strip(kept.back()) == "[all]") kept.pop_back();
            if (i < lines.size() && Strip(lines[i]) == kRtArm64) ++i;
        } else if (line != kRtLine) {
            kept.push_back(lines[i - 1]);
        }
    }
    if (aRt) kept.insert(kept.end(), {"[all]", kRtComment, kRtArm64, kRtLine});
    std::string text;
    for (size_t k = 0; k < kept.size(); ++k) text += (k ? "\n" : "") + kept[k];
    SafeWrite(gBootFile, text + "\n");
}

}  // namespace

bool RunningRt() {
    std::error_code ec;
    if (fs::exists("/sys/kernel/realtime", ec)) return true;
    return std::string(Uname().version).find("PREEMPT_RT") != std::string::npos;
}

bool RtInstalled() {
    std::error_code ec;
    if (!fs::is_regular_file("/boot/" + kRtImage, ec)) return false;
    for (auto &dir : fs::directory_iterator("/usr/lib/modules", ec)) {
        std::string name = dir.path().filename().string();
        const std::string suffix = "-nebulae-rt";
        if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0 &&
            fs::exists(dir.path() / "modules.dep", ec))
            return true;
    }
    return false;
}

}  // namespace kernelswitch

std::string KernelSwitch::Wanted(const std::string &aInstr, const NebConfig &aConfig) {
    std::string value = aConfig.Kernel();
    if (std::find(kKernels.begin(), kKernels.end(), value) == kKernels.end()) {
        NLOG(mLog, WARNING, "%s: unknown kernel value '%s' (rt, normal, any): normal", aInstr.c_str(),
             value.c_str());
        return "normal";
    }
    return value;
}

bool KernelSwitch::SwitchFor(const std::string &aInstr, const NebConfig &aConfig) {
    using namespace kernelswitch;
    try {
        std::string want = Wanted(aInstr, aConfig);
        bool onRt = RunningRt();
        auto [target, boot] = ReadMarker();
        std::string release = Uname().release;
        if (want == "any" || (want == "rt") == onRt) {
            if (want != "any") NLOG(mLog, INFO, "%s wants the %s kernel: already running", aInstr.c_str(), want.c_str());
            if (target) WriteMarker(std::nullopt);
            return false;
        }
        if (want == "rt" && !RtInstalled()) {
            NLOG(mLog, WARNING,
                 "%s wants the RT kernel, but /boot/%s or its modules are missing: plays on the running kernel",
                 aInstr.c_str(), kRtImage.c_str());
            return false;
        }
        if (target == want && boot != BootId()) {
            NLOG(mLog, ERROR,
                 "%s wants the %s kernel, but the restart for it did not switch (running %s): not tried again",
                 aInstr.c_str(), want.c_str(), release.c_str());
            return false;
        }
        NLOG(mLog, INFO, "%s wants the %s kernel (running %s): restarting the Pi", aInstr.c_str(), want.c_str(),
             release.c_str());
        SetBootLine(want == "rt");
        WriteMarker(want);
        std::system("systemctl reboot &");
        return true;
    } catch (const std::exception &e) {
        NLOG(mLog, ERROR, "Kernel switch for %s failed: %s", aInstr.c_str(), e.what());
        return false;
    }
}

}  // namespace neb
