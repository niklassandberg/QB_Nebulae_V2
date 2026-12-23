#include "kernelswitch.h"

#include <fcntl.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#include "pyvalue.h"
#include "settings.h"
#include "textfile.h"

namespace neb {

namespace fs = std::filesystem;

namespace kernelswitch {

std::string BOOT_FILE = "/boot/nebulae-image.txt";
const std::string RT_IMAGE = "kernel8-nebulae-rt.img";
const std::string RT_LINE = "kernel=" + RT_IMAGE;
const std::string RT_COMMENT = "# real-time kernel, set and removed by Nebulae (kernelswitch.py)";
const std::string RT_ARM64 = "arm_64bit=1";
std::string MARKER = "/home/alarm/QB_Nebulae_V2/Code/config/kernel_switch.txt";

namespace {

utsname uname_() {
    utsname u{};
    ::uname(&u);
    return u;
}

std::string bootId() {
    try {
        return strip(textfile::read("/proc/sys/kernel/random/boot_id"));
    } catch (const PyError &) {
        return "";
    }
}

// (target, boot_id)
std::pair<std::optional<std::string>, std::optional<std::string>> readMarker() {
    std::optional<std::string> target, boot;
    try {
        for (auto &line : textfile::lines(MARKER)) {
            size_t comma = line.find(',');
            if (comma == std::string::npos) continue;
            std::string key = strip(line).substr(0, comma), value = strip(line).substr(comma + 1);
            if (key == "target") target = value;
            if (key == "boot_id") boot = value;
        }
    } catch (const PyError &) {
        return {std::nullopt, std::nullopt};
    }
    return {target, boot};
}

void fsyncPath(const std::string &path, int flags) {
    int fd = ::open(path.c_str(), flags);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
}

void safeWrite(const std::string &path, const std::string &text) {
    std::string tmp = path + ".new";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) throw PyError("OSError", "cannot write " + tmp);
        f << text;
    }
    fsyncPath(tmp, O_RDONLY);
    fs::rename(tmp, path);
    fsyncPath(fs::path(path).parent_path().string(), O_RDONLY);
}

void writeMarker(const std::optional<std::string> &target) {
    mountFs("rw");
    try {
        if (!target) {
            std::error_code ec;
            fs::remove(MARKER, ec);
        } else {
            safeWrite(MARKER, "target," + *target + "\nboot_id," + bootId() + "\n");
        }
    } catch (...) {
        mountFs("ro");
        throw;
    }
    mountFs("ro");
}

void setBootLine(bool rt) {
    std::vector<std::string> lines;
    try {
        std::string text = textfile::read(BOOT_FILE);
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
        std::string line = strip(lines[i]);
        ++i;
        if (line == RT_COMMENT) {
            if (!kept.empty() && strip(kept.back()) == "[all]") kept.pop_back();
            if (i < lines.size() && strip(lines[i]) == RT_ARM64) ++i;
        } else if (line != RT_LINE) {
            kept.push_back(lines[i - 1]);
        }
    }
    if (rt) kept.insert(kept.end(), {"[all]", RT_COMMENT, RT_ARM64, RT_LINE});
    std::string text;
    for (size_t k = 0; k < kept.size(); ++k) text += (k ? "\n" : "") + kept[k];
    safeWrite(BOOT_FILE, text + "\n");
}

}  // namespace

bool runningRt() {
    std::error_code ec;
    if (fs::exists("/sys/kernel/realtime", ec)) return true;
    return std::string(uname_().version).find("PREEMPT_RT") != std::string::npos;
}

bool rtInstalled() {
    std::error_code ec;
    if (!fs::is_regular_file("/boot/" + RT_IMAGE, ec)) return false;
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

std::string KernelSwitch::wanted(const std::string &instr, const NebConfig &config) {
    std::string value = config.kernel();
    if (std::find(KERNELS.begin(), KERNELS.end(), value) == KERNELS.end()) {
        NLOG(log_, WARNING, "%s: unknown kernel value '%s' (rt, normal, any): normal", instr.c_str(),
             value.c_str());
        return "normal";
    }
    return value;
}

bool KernelSwitch::switchFor(const std::string &instr, const NebConfig &config) {
    using namespace kernelswitch;
    try {
        std::string want = wanted(instr, config);
        bool onRt = runningRt();
        auto [target, boot] = readMarker();
        std::string release = uname_().release;
        if (want == "any" || (want == "rt") == onRt) {
            if (want != "any") NLOG(log_, INFO, "%s wants the %s kernel: already running", instr.c_str(), want.c_str());
            if (target) writeMarker(std::nullopt);
            return false;
        }
        if (want == "rt" && !rtInstalled()) {
            NLOG(log_, WARNING,
                 "%s wants the RT kernel, but /boot/%s or its modules are missing: plays on the running kernel",
                 instr.c_str(), RT_IMAGE.c_str());
            return false;
        }
        if (target == want && boot != bootId()) {
            NLOG(log_, ERROR,
                 "%s wants the %s kernel, but the restart for it did not switch (running %s): not tried again",
                 instr.c_str(), want.c_str(), release.c_str());
            return false;
        }
        NLOG(log_, INFO, "%s wants the %s kernel (running %s): restarting the Pi", instr.c_str(), want.c_str(),
             release.c_str());
        setBootLine(want == "rt");
        writeMarker(want);
        std::system("systemctl reboot &");
        return true;
    } catch (const std::exception &e) {
        NLOG(log_, ERROR, "Kernel switch for %s failed: %s", instr.c_str(), e.what());
        return false;
    }
}

}  // namespace neb
