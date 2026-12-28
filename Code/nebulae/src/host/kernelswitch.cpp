#include "host/kernelswitch.h"

#include <fcntl.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#include "util/textnum.h"
#include "config/settings.h"
#include "util/textfile.h"

namespace neb {

namespace fs = std::filesystem;

namespace kernelswitch {

std::string gBootFile = "/boot/nebulae-image.txt";
const std::string kRtImage = "kernel8-nebulae-rt.img";
const std::string kRtLine = "kernel=" + kRtImage;
const std::string kRtComment = "# real-time kernel, set and removed by Nebulae";
// The same line as the Python Nebulae wrote it: still recognised.
const std::string kOldRtComment = "# real-time kernel, set and removed by Nebulae (kernelswitch.py)";
const std::string kRtArm64 = "arm_64bit=1";
std::string gMarker = "/home/alarm/QB_Nebulae_V2/Code/config/kernel_switch.txt";

namespace {

utsname Uname() {
    utsname u{};
    ::uname(&u);
    return u;
}

std::string BootId() {
    auto id = textfile::Read("/proc/sys/kernel/random/boot_id");
    return id ? Strip(*id) : "";
}

// (target, boot_id)
std::pair<std::optional<std::string>, std::optional<std::string>> ReadMarker() {
    std::optional<std::string> target, boot;
    auto lines = textfile::Lines(gMarker);
    if (!lines) return {std::nullopt, std::nullopt};
    for (auto &line : *lines) {
        size_t comma = line.find(',');
        if (comma == std::string::npos) continue;
        std::string key = Strip(line).substr(0, comma), value = Strip(line).substr(comma + 1);
        if (key == "target") target = value;
        if (key == "boot_id") boot = value;
    }
    return {target, boot};
}

void FsyncPath(const std::string &aPath, int aFlags) {
    int fd = ::open(aPath.c_str(), aFlags);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
}

// False and aError when it could not be written.
bool SafeWrite(const std::string &aPath, const std::string &aText, std::string &aError) {
    std::string err;
    if (textfile::WriteAtomic(aPath, aText, err)) return true;
    aError = "cannot write " + aPath + ": " + err;
    return false;
}

bool WriteMarker(const std::optional<std::string> &aTarget, std::string &aError) {
    MountFs("rw");
    bool ok = true;
    if (!aTarget) {
        std::error_code ec;
        fs::remove(gMarker, ec);
    } else {
        ok = SafeWrite(gMarker, "target," + *aTarget + "\nboot_id," + BootId() + "\n", aError);
    }
    MountFs("ro");
    return ok;
}

bool SetBootLine(bool aRt, std::string &aError) {
    std::vector<std::string> lines;
    textfile::ReadError error;
    auto read = textfile::Read(gBootFile, &error);
    if (!read && error.code != ENOENT) {
        aError = error.text;
        return false;
    }
    if (read) {
        const std::string &text = *read;
        size_t pos = 0;
        while (pos < text.size()) {
            size_t end = text.find_first_of("\r\n", pos);
            if (end == std::string::npos) end = text.size();
            lines.push_back(text.substr(pos, end - pos));
            pos = end;
            if (pos < text.size() && text[pos] == '\r') ++pos;
            if (pos < text.size() && text[pos] == '\n') ++pos;
        }
    }
    std::vector<std::string> kept;
    size_t i = 0;
    while (i < lines.size()) {
        std::string line = Strip(lines[i]);
        ++i;
        if (line == kRtComment || line == kOldRtComment) {
            if (!kept.empty() && Strip(kept.back()) == "[all]") kept.pop_back();
            if (i < lines.size() && Strip(lines[i]) == kRtArm64) ++i;
        } else if (line != kRtLine) {
            kept.push_back(lines[i - 1]);
        }
    }
    if (aRt) kept.insert(kept.end(), {"[all]", kRtComment, kRtArm64, kRtLine});
    std::string text;
    for (size_t k = 0; k < kept.size(); ++k) text += (k ? "\n" : "") + kept[k];
    return SafeWrite(gBootFile, text + "\n", aError);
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
    std::string error;
    std::string want = Wanted(aInstr, aConfig);
    bool onRt = RunningRt();
    auto [target, boot] = ReadMarker();
    std::string release = Uname().release;
    if (want == "any" || (want == "rt") == onRt) {
        if (want != "any") NLOG(mLog, INFO, "%s wants the %s kernel: already running", aInstr.c_str(), want.c_str());
        if (target) WriteMarker(std::nullopt, error);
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
    if (!SetBootLine(want == "rt", error) || !WriteMarker(want, error)) {
        NLOG(mLog, ERROR, "Kernel switch for %s failed: %s", aInstr.c_str(), error.c_str());
        return false;
    }
    std::system("systemctl reboot &");
    return true;
}

}  // namespace neb
