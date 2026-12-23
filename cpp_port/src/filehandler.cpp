#include "filehandler.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

#include "pyvalue.h"

namespace neb {

namespace fs = std::filesystem;

namespace {

std::string upper(std::string s) {
    for (auto &c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

std::vector<std::string> globEnding(const std::string &directory, const std::string &ext) {
    std::vector<std::string> out;
    std::error_code ec;
    for (auto &entry : fs::directory_iterator(directory.empty() ? "." : directory, ec)) {
        std::string name = entry.path().filename().string();
        if (name.empty() || name[0] == '.' || name.size() < ext.size()) continue;
        if (name.compare(name.size() - ext.size(), ext.size(), ext) == 0) out.push_back(directory + name);
    }
    return out;
}

namespace {

std::string stem(const std::string &path) {
    std::string name = fs::path(path).filename().string();
    size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

}  // namespace

FileHandler::FileHandler(std::string directory, const std::vector<std::string> &extensions)
    : dir(std::move(directory)) {
    for (auto &ext : extensions) {
        auto found = globEnding(dir, ext);
        files.insert(files.end(), found.begin(), found.end());
    }
    // key=lambda v: (v.upper(), v[0].islower())
    std::stable_sort(files.begin(), files.end(), [](const std::string &a, const std::string &b) {
        auto ua = upper(a), ub = upper(b);
        if (ua != ub) return ua < ub;
        bool la = !a.empty() && std::islower(static_cast<unsigned char>(a[0]));
        bool lb = !b.empty() && std::islower(static_cast<unsigned char>(b[0]));
        return la < lb;
    });
    fileCount = static_cast<long long>(files.size());
    if (dir.find("audio") != std::string::npos) {
        NLOG(log_, INFO, "Audio Directory Detected - Checking Capacity");
        conformToSize();
        files = files_to_load;
        fileCount = static_cast<long long>(files.size());
    }
}

void FileHandler::conformToSize() {
    for (auto &f : files) {
        std::error_code ec;
        double b = static_cast<double>(fs::file_size(f, ec)) / 1024.0 / 1024.0;
        NLOG(log_, INFO, "File: %s is %s MB", f.c_str(), pyStr(F(b)).c_str());
        if (totalsize + b < maximum_capacity) {
            totalsize += b;
            files_to_load.push_back(f);
        }
    }
    NLOG(log_, INFO, "Total Size: %s MB", pyStr(F(totalsize)).c_str());
    NLOG(log_, INFO, "Printing List of Loaded Files");
    NLOG(log_, INFO, "=============================");
    for (auto &f : files_to_load) NLOG(log_, INFO, "%s", f.c_str());
    NLOG(log_, INFO, "=============================");
}

std::vector<std::string> FileHandler::getFileNames() const {
    std::vector<std::string> out;
    for (auto &f : files) out.push_back(stem(f));
    return out;
}

std::string FileHandler::getFilename(long long idx) const {
    long long n = static_cast<long long>(files.size());
    if (idx >= n) return "";
    if (idx < -n) throw PyError("IndexError", "list index out of range");
    return stem(files[idx < 0 ? n + idx : idx]);
}

long long FileHandler::getIndex(const std::string &name) const {
    for (size_t i = 0; i < files.size(); ++i)
        if (stem(files[i]) == name) return static_cast<long long>(i);
    return -1;
}

}  // namespace neb
