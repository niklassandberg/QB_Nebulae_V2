#include "fatal.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "posix_compat.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>

#include "nebio_api.h"
#include "textnum.h"
#include "settings.h"

namespace neb {
namespace fatal {

bool gEnabled = false;
int gExitCode = 3;
std::string gMarker = "/run/nebulae-fatal";
std::string gStick = "/mnt/memory/";
std::string gReport = "neb_error.txt";
std::string gScripts = "/home/alarm/QB_Nebulae_V2/Code/scripts/";
int gJournalLines = 50;

std::vector<InstrDir> gInstrDirs = {
    {"instr", "/home/alarm/instr/", ".instr"},
    {"supercollider", "/home/alarm/sc/", ".scd"},
    {"puredata", "/home/alarm/pd/", ".pd"},
    {"programs", "/home/alarm/prog/", ".prog"},
};

namespace {
const std::vector<std::string> kStateExts = {".pages", ".state"};

bool IsFile(const std::string &aPath) {
    struct stat st;
    return ::stat(aPath.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

// os.path.abspath
std::string AbsPath(const std::string &aPath) {
    std::string full = aPath;
    if (full.empty() || full[0] != '/') {
        char cwd[4096];
        full = std::string(::getcwd(cwd, sizeof cwd) ? cwd : "") + "/" + aPath;
    }
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= full.size()) {
        size_t slash = full.find('/', start);
        std::string part = full.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    std::string out;
    for (auto &p : parts) out += "/" + p;
    return out.empty() ? "/" : out;
}

std::string DirName(const std::string &aPath) {
    size_t slash = aPath.rfind('/');
    if (slash == 0) return "/";
    return slash == std::string::npos ? "" : aPath.substr(0, slash);
}

std::string BaseName(const std::string &aPath) {
    size_t slash = aPath.rfind('/');
    return slash == std::string::npos ? aPath : aPath.substr(slash + 1);
}

// os.path.splitext of a base name: leading dots are not an extension.
std::pair<std::string, std::string> SplitExt(const std::string &aName) {
    size_t lead = 0;
    while (lead < aName.size() && aName[lead] == '.') ++lead;
    size_t dot = aName.rfind('.');
    if (dot == std::string::npos || dot < lead) return {aName, ""};
    return {aName.substr(0, dot), aName.substr(dot)};
}

bool IsStateExt(const std::string &aExt) {
    for (auto &e : kStateExts)
        if (aExt == e) return true;
    return false;
}

// str() of Python's OSError for a file.
std::string OsErrorText(int aErr, const std::string &aPath) {
    return "[Errno " + std::to_string(aErr) + "] " + std::strerror(aErr) + ": '" + aPath + "'";
}

void Log(const std::string &aLine) { TheBackend().log(aLine); }

void Touch(const std::string &aPath) {
    int fd = ::open(aPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        Log("Could not write " + aPath + ": " + OsErrorText(errno, aPath));
        return;
    }
    ::close(fd);
}

std::vector<std::string> Files(const std::string &aFolder, const std::string &aName, const std::string &aExt) {
    std::vector<std::string> out;
    std::vector<std::string> exts = {aExt};
    exts.insert(exts.end(), kStateExts.begin(), kStateExts.end());
    for (auto &e : exts)
        if (IsFile(aFolder + aName + e)) out.push_back(aFolder + aName + e);
    return out;
}

std::vector<std::string> TakeOut(const std::pair<std::string, std::string> &aInstrument, bool aMounted) {
    const std::string &bank = aInstrument.first, &name = aInstrument.second;
    const InstrDir *dir = nullptr;
    for (auto &d : gInstrDirs)
        if (d.bank == bank) dir = &d;
    std::vector<std::string> lines = {"Instrument " + name + " (" + bank + ") is taken out of Nebulae."};
    for (auto &f : Files(dir->folder, name, dir->ext)) {
        if (std::remove(f.c_str()) == 0)
            lines.push_back("Deleted on Nebulae: " + f);
        else
            lines.push_back("Could not delete " + f + ": " + std::strerror(errno));
    }
    if (aMounted) {
        for (auto &f : Files(gStick, name, dir->ext)) {
            if (std::rename(f.c_str(), (f + ".bad").c_str()) == 0)
                lines.push_back("Renamed on the stick: " + BaseName(f) + " -> " + BaseName(f) + ".bad");
            else
                lines.push_back("Could not rename " + f + ": " + std::strerror(errno));
        }
    }
    lines.push_back("Save the file as UTF-8, give it its name back and load the instrument again.");
    return lines;
}

bool MountStick() {
    if (TheBackend().stickMounted()) return true;
    TheBackend().run({"bash", gScripts + "usb_power.sh", "on"});
    std::string stick = gStick.substr(0, gStick.size() - 1);
    TheBackend().run({"mount", "/dev/sda1", stick});
    return TheBackend().stickMounted();
}

void WriteReport(const std::vector<std::string> &aReport) {
    std::string text = TheBackend().now() + "\n";
    for (size_t k = 0; k < aReport.size(); ++k) text += (k ? "\n" : "") + aReport[k];
    text += "\n\nLast log lines:\n";
    text += TheBackend().run({"journalctl", "-u", "nebulae", "-n", std::to_string(gJournalLines), "--no-pager", "-o",
                           "short-iso"});
    std::string path = gStick + gReport;
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        Log("Could not write " + path + ": " + OsErrorText(errno, path));
        return;
    }
    bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    int err = errno;
    ::fsync(fd);
    ::close(fd);
    if (!ok) Log("Could not write " + path + ": " + OsErrorText(err, path));
}

std::string Quote(const std::string &aS) {
    std::string out = "'";
    for (char c : aS) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

Backend MakeDefault() {
    Backend b;
    b.log = [](const std::string &aLine) {
        std::fprintf(stderr, "<2>CRITICAL [fatal.cpp]: %s\n", aLine.c_str());
        std::fflush(stderr);
    };
    b.now = [] {
        std::time_t t = std::time(nullptr);
        char buf[32];
        std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", std::localtime(&t));
        return std::string(buf);
    };
    b.stopNebio = [] {
        try {
            TheNebioC().shutdown();
        } catch (const PyError &) {
        }
    };
    b.stickMounted = [] {
        std::ifstream f("/proc/mounts");
        std::string dev, point, rest;
        std::string stick = gStick.substr(0, gStick.size() - 1);
        while (f >> dev >> point && std::getline(f, rest))
            if (point == stick) return true;
        return false;
    };
    b.run = [](const std::vector<std::string> &aCmd) {
        std::string line = "timeout 10";
        for (auto &c : aCmd) line += " " + Quote(c);
        line += " 2>/dev/null";
        std::string out;
        if (std::FILE *p = ::popen(line.c_str(), "r")) {
            char buf[4096];
            size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, n);
            ::pclose(p);
        }
        return out;
    };
    b.exit = [](int aCode) { std::_Exit(aCode); };
    return b;
}
}  // namespace

Backend &TheBackend() {
    static Backend sB = MakeDefault();
    return sB;
}

std::optional<std::pair<std::string, std::string>> InstrumentOf(const std::string &aPath) {
    std::string abs = AbsPath(aPath);
    std::string folder = DirName(abs);
    folder += folder == "/" ? "" : "/";
    auto [name, ext] = SplitExt(BaseName(abs));
    for (auto &d : gInstrDirs) {
        if (folder == d.folder && (ext == d.ext || IsStateExt(ext))) return std::make_pair(d.bank, name);
        if (folder == gStick && (ext == d.ext || (IsStateExt(ext) && IsFile(gStick + name + d.ext))))
            return std::make_pair(d.bank, name);
    }
    return std::nullopt;
}

namespace {
void Stop(const std::string &aPath, size_t aPos) {
    std::vector<std::string> report = {"Nebulae stopped: " + aPath + " is not a UTF-8 text file (byte " +
                                       std::to_string(aPos) + ")."};
    Log(report[0]);
    Touch(gMarker);
    TheBackend().stopNebio();
    TheBackend().run({"sh", gScripts + "nebulae_leds.sh"});
    // Silence: SuperCollider and JACK are services of their own; a program or
    // Pd is a child of Nebulae and goes with it.
    TheBackend().run({"systemctl", "stop", "sclang.service", "jack@*.service"});
    auto instrument = InstrumentOf(aPath);
    if (instrument && gRemountFs) TheBackend().run({"sh", gScripts + "mountfs.sh", "rw"});
    bool mounted = MountStick();
    if (!instrument) {
        report.push_back("It is a Nebulae system file: reinstall the firmware.");
    } else {
        auto more = TakeOut(*instrument, mounted);
        report.insert(report.end(), more.begin(), more.end());
    }
    for (size_t k = 1; k < report.size(); ++k) Log(report[k]);
    if (mounted) {
        WriteReport(report);
        TheBackend().run({"umount", "/dev/sda1"});
    }
}
}  // namespace

void ReportOnStick(const std::vector<std::string> &aReport) {
    for (auto &line : aReport) Log(line);
    if (!gEnabled) return;
    bool wasMounted = TheBackend().stickMounted();
    if (!MountStick()) return;
    WriteReport(aReport);
    if (!wasMounted) TheBackend().run({"umount", "/dev/sda1"});
}

void BadFile(const std::string &aPath, size_t aPos) {
    if (!gEnabled) throw PyError("BadTextFile", aPath + " is not UTF-8 (byte " + std::to_string(aPos) + ")");
    try {
        Stop(aPath, aPos);
    } catch (const std::exception &e) {  // a step that fails must not change the exit code
        Log(std::string("Could not finish the stop: ") + e.what());
    }
    TheBackend().exit(gExitCode);
    std::_Exit(gExitCode);
}

}  // namespace fatal
}  // namespace neb
