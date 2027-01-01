#include "host/fileloader.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "config/configsettings.h"
#include "config/nebconfig.h"
#include "config/settings.h"
#include "host/nebio.h"
#include "host/stick.h"
#include "util/endtimer.h"
#include "util/textfile.h"
#include "util/textnum.h"

namespace neb {

namespace fs = std::filesystem;

namespace fileloader {
std::string gUsbDir = "/mnt/memory";
std::string gHomeDir = "/home/alarm";
const std::string kUsbPower = "bash /home/alarm/QB_Nebulae_V2/Code/scripts/usb_power.sh";
const std::vector<std::string> kStateExts = {".pages", ".state"};
const std::map<std::string, std::string> kStateTypes = {{"sc", ".scd"}, {"prog", ".prog"}};
const std::string kStateRecord = ".stick_states";
}  // namespace fileloader

using namespace fileloader;

namespace {

bool EndsWith(const std::string &aS, const std::string &aEnd) {
    return aS.size() >= aEnd.size() && aS.compare(aS.size() - aEnd.size(), aEnd.size(), aEnd) == 0;
}

std::string Basename(const std::string &aPath) { return fs::path(aPath).filename().string(); }

std::string Join(const std::string &aDir, const std::string &aName) { return (fs::path(aDir) / aName).string(); }

// (size, mtime in whole seconds); nullopt when it cannot be read.
std::optional<std::pair<long long, long long>> SizeAndTime(const std::string &aPath) {
    struct stat st {};
    if (::stat(aPath.c_str(), &st) != 0) return std::nullopt;
    return std::make_pair(static_cast<long long>(st.st_size), static_cast<long long>(st.st_mtime));
}

void FsyncPath(const std::string &aPath) {
    int fd = ::open(aPath.c_str(), O_RDONLY);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
}

}  // namespace

FileLoader::FileLoader() {
    mDirtypes["audio"] = {".wav", ".aif", ".aiff", ".flac"};
    mDirtypes["instr"] = {".instr"};
    mDirtypes["pd"] = {".pd", ".pd_linux"};
    mDirtypes["csd"] = {".csd"};
    mDirtypes["sc"] = {".scd", ".sc"};
    mDirtypes["scripts"] = {".sh", ".neb"};
    mDirtypes["prog"] = {".prog"};
    mDirtypes["other"] = {".c", ".cpp", ".cc"};
    mUsbMounted = IsUsbMounted();
}

bool FileLoader::TypeIsCurrent(const std::string &aFileType) {
    std::string fullDir = gHomeDir + "/" + aFileType;
    std::set<std::string> local;
    std::error_code ec;
    fs::directory_iterator it(fullDir, ec);
    if (ec) return false;
    for (auto &entry : it) {
        std::string name = entry.path().filename().string();
        if (!KeepLocal(aFileType, name)) local.insert(name);
    }
    std::vector<std::string> usb = TypeFiles(aFileType);
    std::set<std::string> names;
    for (auto &f : usb) names.insert(Basename(f));
    if (local != names) return false;
    for (auto &f : usb) {
        auto stick = SizeAndTime(f), pi = SizeAndTime(Join(fullDir, Basename(f)));
        if (!stick || !pi || *stick != *pi) return false;
    }
    return ChangedStates(aFileType, usb).empty();
}

bool FileLoader::KeepLocal(const std::string &aFileType, const std::string &aName) const {
    if (!aName.empty() && aName[0] == '.') return true;
    if (!kStateTypes.count(aFileType)) return false;
    for (auto &ext : kStateExts)
        if (EndsWith(aName, ext)) return true;
    return false;
}

std::vector<std::string> FileLoader::ChangedStates(const std::string &aFileType, const std::vector<std::string> &aUsb) {
    std::vector<std::string> changed;
    auto type = kStateTypes.find(aFileType);
    if (type == kStateTypes.end()) return changed;
    const std::string &ext = type->second;
    auto record = ReadStateRecord(aFileType);
    for (auto &f : aUsb) {
        if (!EndsWith(f, ext)) continue;
        for (auto &stateExt : kStateExts) {
            std::string state = f.substr(0, f.size() - ext.size()) + stateExt;
            std::error_code ec;
            if (!fs::is_regular_file(state, ec)) continue;
            auto it = record.find(Basename(state));
            if (it == record.end() || it->second != SizeAndTime(state)) changed.push_back(state);
        }
    }
    return changed;
}

std::map<std::string, std::pair<long long, long long>> FileLoader::ReadStateRecord(const std::string &aFileType) {
    std::map<std::string, std::pair<long long, long long>> record;
    std::ifstream f(Join(Join(gHomeDir, aFileType), kStateRecord));
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::vector<std::string> parts;
        std::string word;
        while (in >> word) parts.push_back(word);
        if (parts.size() != 3) continue;
        auto size = ParseInt(parts[1]), mtime = ParseInt(parts[2]);
        // A line that is not a number ends the reading.
        if (!size || !mtime) break;
        record[parts[0]] = {*size, *mtime};
    }
    return record;
}

void FileLoader::CopyStates(const std::string &aFileType, const std::vector<std::string> &aUsb,
                            const std::string &aFullDir) {
    auto changed = ChangedStates(aFileType, aUsb);
    if (changed.empty()) return;
    auto record = ReadStateRecord(aFileType);
    for (auto &f : changed) {
        std::string error;
        auto st = SizeAndTime(f);
        if (!CopyFile(f, aFullDir, error) || !st) {
            NLOG(mLog, ERROR, "Could not copy %s: %s", f.c_str(), error.c_str());
            continue;
        }
        record[Basename(f)] = *st;
        NLOG(mLog, INFO, "Saved values from the stick: %s", Basename(f).c_str());
    }
    std::string text, err;
    for (auto &[name, st] : record) text += name + " " + std::to_string(st.first) + " " + std::to_string(st.second) + "\n";
    if (!textfile::WriteAtomic(Join(aFullDir, kStateRecord), text, err))
        NLOG(mLog, ERROR, "Could not write %s: %s", kStateRecord.c_str(), err.c_str());
}

// shutil.copy2 (contents, mode, mtime) and fsync.
std::optional<std::string> FileLoader::CopyFile(const std::string &aF, const std::string &aFullDir,
                                                std::string &aError) {
    std::error_code ec;
    std::string dest = fs::is_directory(aFullDir, ec) ? Join(aFullDir, Basename(aF)) : aFullDir;
    if (!fs::copy_file(aF, dest, fs::copy_options::overwrite_existing, ec) || ec) {
        aError = ec.message();
        return std::nullopt;
    }
    fs::permissions(dest, fs::status(aF, ec).permissions(), ec);
    fs::last_write_time(dest, fs::last_write_time(aF, ec), ec);
    FsyncPath(dest);
    return dest;
}

std::vector<std::string> FileLoader::TypeFiles(const std::string &aFileType) {
    std::vector<std::string> files;
    for (auto &ext : mDirtypes[aFileType]) {
        std::vector<std::string> found;
        std::error_code ec;
        for (auto &entry : fs::directory_iterator(gUsbDir, ec)) {
            std::string name = entry.path().filename().string();
            if (name[0] != '.' && EndsWith(name, ext)) found.push_back(gUsbDir + "/" + name);
        }
        std::sort(found.begin(), found.end());
        files.insert(files.end(), found.begin(), found.end());
    }
    if (aFileType == "prog") {
        auto runs = ProgRunFiles(files);
        files.insert(files.end(), runs.begin(), runs.end());
    }
    return files;
}

std::vector<std::string> FileLoader::ProgRunFiles(const std::vector<std::string> &aProgs) {
    std::vector<std::string> runs;
    for (auto &prog : aProgs) {
        std::string error;
        auto config = NebConfig::ReadFile(prog, &error);
        if (!config) {
            NLOG(mLog, ERROR, "Could not read %s", error.c_str());
            continue;
        }
        std::string run = Strip(config->Value("run", ""));
        std::string path = Join(gUsbDir, run);
        std::error_code ec;
        if (!run.empty() && run.find('/') == std::string::npos && fs::is_regular_file(path, ec) &&
            std::find(runs.begin(), runs.end(), path) == runs.end())
            runs.push_back(path);
    }
    return runs;
}

std::string FileLoader::CopyFileInternaly(const std::string &aFilepath, const std::string &aDestPath) {
    std::error_code ec;
    if (fs::is_regular_file(aFilepath, ec) && fs::is_directory(aDestPath, ec)) {
        std::string dest = Join(aDestPath, Basename(aFilepath));
        fs::copy_file(aFilepath, dest, fs::copy_options::overwrite_existing, ec);
        fs::last_write_time(dest, fs::last_write_time(aFilepath, ec), ec);
        return dest;
    }
    NLOG(mLog, ERROR, "Invalid file or destination path, returning original filepath.");
    return aFilepath;
}

void FileLoader::Reload() {
    // Without a stick nothing runs: no remount of the SD, no process.
    stick::PowerOn();
    if (!stick::Device()) return;
    EndTimer t;
    Mount();
    if (!mUsbMounted) return;
    std::vector<std::string> changed;
    for (const char *ft : {"audio", "instr", "pd", "sc", "scripts", "prog"})
        if (!TypeFiles(ft).empty() && !TypeIsCurrent(ft)) changed.push_back(ft);
    if (!changed.empty()) {
        // The SD is writable only for the copy: the comparison only reads.
        MountFs("rw");
        LaunchBootled(1);
        std::string list;
        for (auto &ft : changed) {
            CopyType(ft);
            list += (list.empty() ? "" : ", ") + ft;
        }
        NLOG(mLog, INFO, "Modified content: %s", list.c_str());
        if (mLedProcess) {
            nebio::LedAnimationStop();
            mLedProcess = false;
        }
        MountFs("ro");
    } else {
        NLOG(mLog, INFO, "No modified content.");
    }
    Umount(false);
    NLOG(mLog, INFO, "Time it took: %lld", t.End());
}

void FileLoader::Mount() {
    NLOG(mLog, INFO, "Mounting USB Device");
    stick::PowerOn();
    mUsbMounted = stick::Mount(gUsbDir);
}

void FileLoader::Umount(bool aSync) {
    NLOG(mLog, INFO, "Unmounting USB Device");
    stick::Umount(gUsbDir);
    if (aSync) {
        NLOG(mLog, INFO, "Sync filebuffers to disk.");
        std::system("sync");
    }
    mUsbMounted = IsUsbMounted();
    if (TheConfigSettings().ServicesQuiet()) std::system((kUsbPower + " off").c_str());
}

bool FileLoader::IsUsbMounted() {
    std::ifstream f("/proc/mounts");
    if (!f) {
        NLOG(mLog, ERROR, "Could not check for mounted drives.");
        return false;
    }
    std::string line;
    while (std::getline(f, line))
        if (line.find(gUsbDir) != std::string::npos) return true;
    return false;
}

void FileLoader::CopyFileToUsb(const std::string &aFilepath) {
    std::error_code ec;
    if (!fs::is_regular_file(aFilepath, ec)) return;
    MountFs("rw");
    Mount();
    if (IsUsbMounted()) {
        std::system(("cp " + aFilepath + " " + gUsbDir).c_str());
        Umount();
    }
    MountFs("ro");
}

void FileLoader::CopyType(const std::string &aFileType) {
    std::vector<std::string> files = TypeFiles(aFileType);
    if (files.empty()) return;
    std::string fullDir = gHomeDir + "/" + aFileType;
    std::error_code ec;
    fs::create_directories(fullDir, ec);
    NLOG(mLog, INFO, "Erasing %s", fullDir.c_str());
    for (auto &entry : fs::directory_iterator(fullDir, ec)) {
        std::string name = entry.path().filename().string();
        if (!KeepLocal(aFileType, name) && entry.is_regular_file()) fs::remove(entry.path(), ec);
    }
    for (auto &f : files) {
        std::string error;
        auto dest = CopyFile(f, fullDir, error);
        if (!dest) {
            NLOG(mLog, ERROR, "Could not copy %s: %s", f.c_str(), error.c_str());
            continue;
        }
        if (aFileType == "prog" && !EndsWith(*dest, ".prog"))
            fs::permissions(*dest, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                       fs::perms::others_read | fs::perms::others_exec, ec);
    }
    CopyStates(aFileType, files, fullDir);
    FsyncPath(fullDir);
}

void FileLoader::LaunchBootled(int aMode) {
    NLOG(mLog, INFO, "Starting loading LED animation");
    nebio::LedAnimation(aMode == 0 ? "loading" : "loadingusb");
    mLedProcess = true;
}

}  // namespace neb
