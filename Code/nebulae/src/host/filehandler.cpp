#include "host/filehandler.h"
#include "util/nebassert.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

#include "util/textnum.h"

namespace neb {

namespace fs = std::filesystem;

namespace {

std::string Upper(std::string aS) {
    for (auto &c : aS) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return aS;
}

}  // namespace

std::vector<std::string> GlobEnding(const std::string &aDirectory, const std::string &aExt) {
    std::vector<std::string> out;
    std::error_code ec;
    for (auto &entry : fs::directory_iterator(aDirectory.empty() ? "." : aDirectory, ec)) {
        std::string name = entry.path().filename().string();
        if (name.empty() || name[0] == '.' || name.size() < aExt.size()) continue;
        if (name.compare(name.size() - aExt.size(), aExt.size(), aExt) == 0) out.push_back(aDirectory + name);
    }
    return out;
}

namespace {

std::string Stem(const std::string &aPath) {
    std::string name = fs::path(aPath).filename().string();
    size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

}  // namespace

FileHandler::FileHandler(std::string aDirectory, const std::vector<std::string> &aExtensions)
    : mDir(std::move(aDirectory)) {
    for (auto &ext : aExtensions) {
        auto found = GlobEnding(mDir, ext);
        mFiles.insert(mFiles.end(), found.begin(), found.end());
    }
    // key=lambda v: (v.upper(), v[0].islower())
    std::stable_sort(mFiles.begin(), mFiles.end(), [](const std::string &aA, const std::string &aB) {
        auto ua = Upper(aA), ub = Upper(aB);
        if (ua != ub) return ua < ub;
        bool la = !aA.empty() && std::islower(static_cast<unsigned char>(aA[0]));
        bool lb = !aB.empty() && std::islower(static_cast<unsigned char>(aB[0]));
        return la < lb;
    });
    mFileCount = static_cast<long long>(mFiles.size());
    if (mDir.find("audio") != std::string::npos) {
        NLOG(mLog, INFO, "Audio Directory Detected - Checking Capacity");
        ConformToSize();
        mFiles = mFilesToLoad;
        mFileCount = static_cast<long long>(mFiles.size());
    }
}

void FileHandler::ConformToSize() {
    for (auto &f : mFiles) {
        std::error_code ec;
        double b = static_cast<double>(fs::file_size(f, ec)) / 1024.0 / 1024.0;
        NLOG(mLog, INFO, "File: %s is %s MB", f.c_str(), NumText(b).c_str());
        if (mTotalsize + b < mMaximumCapacity) {
            mTotalsize += b;
            mFilesToLoad.push_back(f);
        }
    }
    NLOG(mLog, INFO, "Total Size: %s MB", NumText(mTotalsize).c_str());
    NLOG(mLog, INFO, "Printing List of Loaded Files");
    NLOG(mLog, INFO, "=============================");
    for (auto &f : mFilesToLoad) NLOG(mLog, INFO, "%s", f.c_str());
    NLOG(mLog, INFO, "=============================");
}

std::vector<std::string> FileHandler::GetFileNames() const {
    std::vector<std::string> out;
    for (auto &f : mFiles) out.push_back(Stem(f));
    return out;
}

std::string FileHandler::GetFilename(long long aIdx) const {
    long long n = static_cast<long long>(mFiles.size());
    if (aIdx >= n) return "";
    NEB_ASSERT(aIdx >= 0, "file %lld of %lld", aIdx, n);
    return Stem(mFiles[static_cast<size_t>(aIdx)]);
}

long long FileHandler::GetIndex(const std::string &aName) const {
    for (size_t i = 0; i < mFiles.size(); ++i)
        if (Stem(mFiles[i]) == aName) return static_cast<long long>(i);
    return -1;
}

}  // namespace neb
