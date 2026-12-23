#include "fileloader.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "configsettings.h"
#include "endtimer.h"
#include "nebconfig.h"
#include "nebio.h"
#include "pyvalue.h"
#include "settings.h"

namespace neb {

namespace fs = std::filesystem;

namespace fileloader {
std::string USB_DIR = "/mnt/memory";
std::string HOME_DIR = "/home/alarm";
const std::string USB_POWER = "bash /home/alarm/QB_Nebulae_V2/Code/scripts/usb_power.sh";
const std::vector<std::string> STATE_EXTS = {".pages", ".state"};
const std::map<std::string, std::string> STATE_TYPES = {{"sc", ".scd"}, {"prog", ".prog"}};
const std::string STATE_RECORD = ".stick_states";
}  // namespace fileloader

using namespace fileloader;

namespace {

bool endsWith(const std::string &s, const std::string &end) {
    return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}

std::string basename(const std::string &path) { return fs::path(path).filename().string(); }

std::string join(const std::string &dir, const std::string &name) { return (fs::path(dir) / name).string(); }

// (size, int(mtime)); PyError OSError when it cannot be read.
std::pair<long long, long long> sizeAndTime(const std::string &path) {
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) throw PyError("OSError", path);
    return {static_cast<long long>(st.st_size), static_cast<long long>(st.st_mtime)};
}

void fsyncPath(const std::string &path) {
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) throw PyError("OSError", path);
    ::fsync(fd);
    ::close(fd);
}

}  // namespace

FileLoader::FileLoader() {
    dirtypes["audio"] = {".wav", ".aif", ".aiff", ".flac"};
    dirtypes["instr"] = {".instr"};
    dirtypes["pd"] = {".pd", ".pd_linux"};
    dirtypes["csd"] = {".csd"};
    dirtypes["sc"] = {".scd", ".sc"};
    dirtypes["scripts"] = {".sh", ".neb"};
    dirtypes["prog"] = {".prog"};
    dirtypes["other"] = {".c", ".cpp", ".cc"};
    usb_mounted = isUSBMounted();
}

bool FileLoader::typeIsCurrent(const std::string &fileType) {
    std::string fullDir = HOME_DIR + "/" + fileType;
    try {
        std::set<std::string> local;
        std::error_code ec;
        fs::directory_iterator it(fullDir, ec);
        if (ec) return false;
        for (auto &entry : it) {
            std::string name = entry.path().filename().string();
            if (!keepLocal(fileType, name)) local.insert(name);
        }
        std::vector<std::string> usb = typeFiles(fileType);
        std::set<std::string> names;
        for (auto &f : usb) names.insert(basename(f));
        if (local != names) return false;
        for (auto &f : usb)
            if (sizeAndTime(f) != sizeAndTime(join(fullDir, basename(f)))) return false;
        return changedStates(fileType, usb).empty();
    } catch (const PyError &) {
        return false;
    }
}

bool FileLoader::keepLocal(const std::string &fileType, const std::string &name) const {
    if (!name.empty() && name[0] == '.') return true;
    if (!STATE_TYPES.count(fileType)) return false;
    for (auto &ext : STATE_EXTS)
        if (endsWith(name, ext)) return true;
    return false;
}

std::vector<std::string> FileLoader::changedStates(const std::string &fileType, const std::vector<std::string> &usb) {
    std::vector<std::string> changed;
    auto type = STATE_TYPES.find(fileType);
    if (type == STATE_TYPES.end()) return changed;
    const std::string &ext = type->second;
    auto record = readStateRecord(fileType);
    for (auto &f : usb) {
        if (!endsWith(f, ext)) continue;
        for (auto &state_ext : STATE_EXTS) {
            std::string state = f.substr(0, f.size() - ext.size()) + state_ext;
            std::error_code ec;
            if (!fs::is_regular_file(state, ec)) continue;
            auto it = record.find(basename(state));
            if (it == record.end() || it->second != sizeAndTime(state)) changed.push_back(state);
        }
    }
    return changed;
}

std::map<std::string, std::pair<long long, long long>> FileLoader::readStateRecord(const std::string &fileType) {
    std::map<std::string, std::pair<long long, long long>> record;
    std::ifstream f(join(join(HOME_DIR, fileType), STATE_RECORD));
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::vector<std::string> parts;
        std::string word;
        while (in >> word) parts.push_back(word);
        if (parts.size() != 3) continue;
        auto size = pyInt(parts[1]), mtime = pyInt(parts[2]);
        // ValueError ends the reading, as in fileloader.py.
        if (!size || !mtime) break;
        record[parts[0]] = {*size, *mtime};
    }
    return record;
}

void FileLoader::copyStates(const std::string &fileType, const std::vector<std::string> &usb,
                            const std::string &fullDir) {
    auto changed = changedStates(fileType, usb);
    if (changed.empty()) return;
    auto record = readStateRecord(fileType);
    for (auto &f : changed) {
        try {
            copyFile(f, fullDir);
            record[basename(f)] = sizeAndTime(f);
            NLOG(log_, INFO, "Saved values from the stick: %s", basename(f).c_str());
        } catch (const std::exception &e) {
            NLOG(log_, ERROR, "Could not copy %s: %s", f.c_str(), e.what());
        }
    }
    std::ofstream out(join(fullDir, STATE_RECORD), std::ios::trunc);
    if (!out) {
        NLOG(log_, ERROR, "Could not write %s", STATE_RECORD.c_str());
        return;
    }
    for (auto &[name, st] : record) out << name << " " << st.first << " " << st.second << "\n";
}

// shutil.copy2 (contents, mode, mtime) and fsync.
std::string FileLoader::copyFile(const std::string &f, const std::string &fullDir) {
    std::string dest = fs::is_directory(fullDir) ? join(fullDir, basename(f)) : fullDir;
    fs::copy_file(f, dest, fs::copy_options::overwrite_existing);
    fs::permissions(dest, fs::status(f).permissions());
    fs::last_write_time(dest, fs::last_write_time(f));
    fsyncPath(dest);
    return dest;
}

std::vector<std::string> FileLoader::typeFiles(const std::string &fileType) {
    std::vector<std::string> files;
    for (auto &ext : dirtypes[fileType]) {
        std::vector<std::string> found;
        std::error_code ec;
        for (auto &entry : fs::directory_iterator(USB_DIR, ec)) {
            std::string name = entry.path().filename().string();
            if (name[0] != '.' && endsWith(name, ext)) found.push_back(USB_DIR + "/" + name);
        }
        std::sort(found.begin(), found.end());
        files.insert(files.end(), found.begin(), found.end());
    }
    if (fileType == "prog") {
        auto runs = progRunFiles(files);
        files.insert(files.end(), runs.begin(), runs.end());
    }
    return files;
}

std::vector<std::string> FileLoader::progRunFiles(const std::vector<std::string> &progs) {
    std::vector<std::string> runs;
    for (auto &prog : progs) {
        std::string run;
        try {
            run = strip(NebConfig::readFile(prog).value("run", ""));
        } catch (const PyError &e) {
            NLOG(log_, ERROR, "Could not read %s: %s", prog.c_str(), e.what());
            continue;
        }
        std::string path = join(USB_DIR, run);
        std::error_code ec;
        if (!run.empty() && run.find('/') == std::string::npos && fs::is_regular_file(path, ec) &&
            std::find(runs.begin(), runs.end(), path) == runs.end())
            runs.push_back(path);
    }
    return runs;
}

std::string FileLoader::copyFileInternaly(const std::string &filepath, const std::string &destPath) {
    std::error_code ec;
    if (fs::is_regular_file(filepath, ec) && fs::is_directory(destPath, ec)) {
        std::string dest = join(destPath, basename(filepath));
        fs::copy_file(filepath, dest, fs::copy_options::overwrite_existing, ec);
        fs::last_write_time(dest, fs::last_write_time(filepath, ec), ec);
        return dest;
    }
    NLOG(log_, ERROR, "Invalid file or destination path, returning original filepath.");
    return filepath;
}

void FileLoader::reload() {
    mountFs("rw");
    EndTimer t;
    mount();
    if (usb_mounted) {
        std::vector<std::string> changed;
        for (const char *ft : {"audio", "instr", "pd", "sc", "scripts", "prog"})
            if (!typeFiles(ft).empty() && !typeIsCurrent(ft)) changed.push_back(ft);
        if (!changed.empty()) {
            launch_bootled(1);
            std::string list;
            for (auto &ft : changed) {
                copyType(ft);
                list += (list.empty() ? "" : ", ") + ft;
            }
            NLOG(log_, INFO, "Modified content: %s", list.c_str());
        } else {
            NLOG(log_, INFO, "No modified content.");
        }
        umount(false);
        NLOG(log_, INFO, "Time it took: %lld", t.end());
    }
    if (led_process) {
        nebio::led_animation_stop();
        led_process = false;
    }
    mountFs("ro");
}

void FileLoader::mount() {
    NLOG(log_, INFO, "Mounting USB Device");
    std::system((USB_POWER + " on").c_str());
    std::system("mount /dev/sda1 /mnt/memory");
    usb_mounted = isUSBMounted();
}

void FileLoader::umount(bool sync) {
    NLOG(log_, INFO, "Unmounting USB Device");
    std::system("umount /dev/sda1");
    if (sync) {
        NLOG(log_, INFO, "Sync filebuffers to disk.");
        std::system("sync");
    }
    usb_mounted = isUSBMounted();
    if (configSettings().servicesQuiet()) std::system((USB_POWER + " off").c_str());
}

bool FileLoader::isUSBMounted() {
    std::ifstream f("/proc/mounts");
    if (!f) {
        NLOG(log_, ERROR, "Could not check for mounted drives.");
        return false;
    }
    std::string line;
    while (std::getline(f, line))
        if (line.find(USB_DIR) != std::string::npos) return true;
    return false;
}

void FileLoader::copyFileToUSB(const std::string &filepath) {
    std::error_code ec;
    if (!fs::is_regular_file(filepath, ec)) return;
    mountFs("rw");
    mount();
    if (isUSBMounted()) {
        std::system(("cp " + filepath + " " + USB_DIR).c_str());
        umount();
    }
    mountFs("ro");
}

void FileLoader::copyType(const std::string &fileType) {
    std::vector<std::string> files = typeFiles(fileType);
    if (files.empty()) return;
    std::string fullDir = HOME_DIR + "/" + fileType;
    std::error_code ec;
    fs::create_directories(fullDir, ec);
    NLOG(log_, INFO, "Erasing %s", fullDir.c_str());
    for (auto &entry : fs::directory_iterator(fullDir, ec)) {
        std::string name = entry.path().filename().string();
        if (!keepLocal(fileType, name) && entry.is_regular_file()) fs::remove(entry.path(), ec);
    }
    for (auto &f : files) {
        try {
            std::string dest = copyFile(f, fullDir);
            if (fileType == "prog" && !endsWith(dest, ".prog"))
                fs::permissions(dest, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                          fs::perms::others_read | fs::perms::others_exec);
        } catch (const std::exception &e) {
            NLOG(log_, ERROR, "Could not copy %s: %s", f.c_str(), e.what());
        }
    }
    copyStates(fileType, files, fullDir);
    try {
        fsyncPath(fullDir);
    } catch (const PyError &) {
    }
}

void FileLoader::launch_bootled(int mode) {
    NLOG(log_, INFO, "Starting loading LED animation");
    nebio::led_animation(mode == 0 ? "loading" : "loadingusb");
    led_process = true;
}

}  // namespace neb
