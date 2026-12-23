// fileloader.py: the USB stick's files copied onto the Pi when they changed.
// Saved values next to an instrument (STATE_EXTS) are never erased by a load;
// the stick's copy replaces them only when it is new or changed
// (STATE_RECORD). The Pi only.
#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "classlogger.h"

namespace neb {

namespace fileloader {
extern std::string USB_DIR;
extern std::string HOME_DIR;
extern const std::string USB_POWER;
extern const std::vector<std::string> STATE_EXTS;
extern const std::map<std::string, std::string> STATE_TYPES;
extern const std::string STATE_RECORD;
}  // namespace fileloader

class FileLoader {
public:
    FileLoader();

    // Same names, sizes and mtimes as on the stick.
    bool typeIsCurrent(const std::string &fileType);
    bool keepLocal(const std::string &fileType, const std::string &name) const;
    std::vector<std::string> changedStates(const std::string &fileType, const std::vector<std::string> &usb);
    std::map<std::string, std::pair<long long, long long>> readStateRecord(const std::string &fileType);
    void copyStates(const std::string &fileType, const std::vector<std::string> &usb, const std::string &fullDir);
    std::string copyFile(const std::string &f, const std::string &fullDir);
    std::vector<std::string> typeFiles(const std::string &fileType);
    // A binary has no extension: it comes along with the .prog that runs it.
    std::vector<std::string> progRunFiles(const std::vector<std::string> &progs);
    std::string copyFileInternaly(const std::string &filepath, const std::string &destPath);
    void reload();
    void mount();
    void umount(bool sync = true);
    bool isUSBMounted();
    void copyFileToUSB(const std::string &filepath);
    void copyType(const std::string &fileType);
    void launch_bootled(int mode);

    std::map<std::string, std::vector<std::string>> dirtypes;
    bool usb_mounted = false;
    bool led_process = false;

private:
    Logger log_{"FileLoader"};
};

}  // namespace neb
