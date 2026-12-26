// The files of a folder with given extensions, sorted; the
// audio folder only up to 75 MB in all.
#pragma once

#include <string>
#include <vector>

#include "classlogger.h"

namespace neb {

// glob.glob(directory + '*' + ext): the names ending in ext, not hidden.
std::vector<std::string> GlobEnding(const std::string &aDirectory, const std::string &aExt);

// What the instr selector lists: a bank's files, or the configsettings page.
class FileList {
public:
    virtual ~FileList() = default;
    virtual long long NumFiles() const = 0;
    virtual std::string GetFilename(long long aIdx) const = 0;  // "": none
    virtual long long GetIndex(const std::string &aName) const = 0;  // -1: none
};

class FileHandler : public FileList {
public:
    // directory ends in "/", as glob.glob(directory + '*' + ext) needs.
    FileHandler(std::string aDirectory, const std::vector<std::string> &aExtensions);

    std::vector<std::string> GetFileNames() const;  // without folder and extension
    std::string GetFilename(long long aIdx) const override;  // negative from the end
    long long GetIndex(const std::string &aName) const override;
    long long NumFiles() const override { return mFileCount; }

    std::string mDir;
    double mMaximumCapacity = 75;  // MB
    std::vector<std::string> mFiles;
    double mTotalsize = 0;
    std::vector<std::string> mFilesToLoad;
    long long mFileCount = 0;

private:
    void ConformToSize();
    Logger mLog{"FileHandler"};
};

}  // namespace neb
