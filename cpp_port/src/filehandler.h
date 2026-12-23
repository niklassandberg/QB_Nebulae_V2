// filehandler.py: the files of a folder with given extensions, sorted; the
// audio folder only up to 75 MB in all.
#pragma once

#include <string>
#include <vector>

#include "classlogger.h"

namespace neb {

// glob.glob(directory + '*' + ext): the names ending in ext, not hidden.
std::vector<std::string> globEnding(const std::string &directory, const std::string &ext);

// What the instr selector lists: a bank's files, or the configsettings page.
class FileList {
public:
    virtual ~FileList() = default;
    virtual long long numFiles() const = 0;
    virtual std::string getFilename(long long idx) const = 0;  // "": none (Python: None)
    virtual long long getIndex(const std::string &name) const = 0;  // -1: none (Python: None)
};

class FileHandler : public FileList {
public:
    // directory ends in "/", as glob.glob(directory + '*' + ext) needs.
    FileHandler(std::string directory, const std::vector<std::string> &extensions);

    std::vector<std::string> getFileNames() const;  // without folder and extension
    std::string getFilename(long long idx) const override;  // negative from the end
    long long getIndex(const std::string &name) const override;
    long long numFiles() const override { return fileCount; }

    std::string dir;
    double maximum_capacity = 75;  // MB
    std::vector<std::string> files;
    double totalsize = 0;
    std::vector<std::string> files_to_load;
    long long fileCount = 0;

private:
    void conformToSize();
    Logger log_{"FileHandler"};
};

}  // namespace neb
