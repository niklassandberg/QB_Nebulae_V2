// The USB stick's files copied onto the Pi when they changed.
// Saved values next to an instrument (kStateExts) are never erased by a load;
// the stick's copy replaces them only when it is new or changed
// (kStateRecord). The Pi only.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "util/classlogger.h"

namespace neb {

namespace fileloader {
extern std::string gUsbDir;
extern std::string gHomeDir;
extern const std::string kUsbPower;
extern const std::vector<std::string> kStateExts;
extern const std::map<std::string, std::string> kStateTypes;
extern const std::string kStateRecord;
}  // namespace fileloader

class FileLoader {
public:
    FileLoader();

    // Same names, sizes and mtimes as on the stick.
    bool TypeIsCurrent(const std::string &aFileType);
    bool KeepLocal(const std::string &aFileType, const std::string &aName) const;
    std::vector<std::string> ChangedStates(const std::string &aFileType, const std::vector<std::string> &aUsb);
    std::map<std::string, std::pair<long long, long long>> ReadStateRecord(const std::string &aFileType);
    void CopyStates(const std::string &aFileType, const std::vector<std::string> &aUsb, const std::string &aFullDir);
    // The copy's path; nullopt and aError when it could not be made.
    std::optional<std::string> CopyFile(const std::string &aF, const std::string &aFullDir, std::string &aError);
    std::vector<std::string> TypeFiles(const std::string &aFileType);
    // A binary has no extension: it comes along with the .prog that runs it.
    std::vector<std::string> ProgRunFiles(const std::vector<std::string> &aProgs);
    std::string CopyFileInternaly(const std::string &aFilepath, const std::string &aDestPath);
    void Reload();
    void Mount();
    void Umount(bool aSync = true);
    bool IsUsbMounted();
    void CopyFileToUsb(const std::string &aFilepath);
    void CopyType(const std::string &aFileType);
    void LaunchBootled(int aMode);

    std::map<std::string, std::vector<std::string>> mDirtypes;
    bool mUsbMounted = false;
    bool mLedProcess = false;

private:
    Logger mLog{"FileLoader"};
};

}  // namespace neb
