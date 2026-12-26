#include "textfile.h"

#include <fcntl.h>
#include <unistd.h>

#include "posix_compat.h"

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "fatal.h"
#include "textnum.h"

namespace neb {
namespace textfile {

namespace {
const std::string kBom = "\xef\xbb\xbf";

// Length of the UTF-8 sequence at data[i], 0 when it is not valid: the same
// bytes Python's strict decoder rejects (overlong forms, surrogates, > U+10FFFF).
size_t Utf8Length(const std::string &aData, size_t aI) {
    auto at = [&](size_t aK) { return static_cast<unsigned char>(aData[aK]); };
    unsigned char c = at(aI);
    if (c < 0x80) return 1;
    size_t n;
    unsigned char lo = 0x80, hi = 0xBF;
    if (c >= 0xC2 && c <= 0xDF) {
        n = 2;
    } else if (c >= 0xE0 && c <= 0xEF) {
        n = 3;
        if (c == 0xE0) lo = 0xA0;
        if (c == 0xED) hi = 0x9F;
    } else if (c >= 0xF0 && c <= 0xF4) {
        n = 4;
        if (c == 0xF0) lo = 0x90;
        if (c == 0xF4) hi = 0x8F;
    } else {
        return 0;
    }
    if (aI + n > aData.size()) {
        // Python reports a truncated sequence at its first byte as well.
        return 0;
    }
    if (at(aI + 1) < lo || at(aI + 1) > hi) return 0;
    for (size_t k = 2; k < n; ++k)
        if (at(aI + k) < 0x80 || at(aI + k) > 0xBF) return 0;
    return n;
}

PyError OsError(int aErr, const std::string &aPath) {
    const char *type = aErr == ENOENT ? "FileNotFoundError"
                       : (aErr == EACCES || aErr == EPERM) ? "PermissionError"
                       : aErr == EISDIR ? "IsADirectoryError"
                                       : "OSError";
    return PyError(type, aPath + ": " + std::strerror(aErr));
}
}  // namespace

std::string Decode(const std::string &aData, const std::string &aPath) {
    size_t skip = aData.compare(0, kBom.size(), kBom) == 0 ? kBom.size() : 0;
    for (size_t i = skip; i < aData.size();) {
        size_t n = Utf8Length(aData, i);
        if (n == 0) fatal::BadFile(aPath, i);
        i += n;
    }
    std::string text;
    text.reserve(aData.size() - skip);
    for (size_t i = skip; i < aData.size(); ++i) {
        if (aData[i] == '\r') {
            text += '\n';
            if (i + 1 < aData.size() && aData[i + 1] == '\n') ++i;
        } else {
            text += aData[i];
        }
    }
    return text;
}

std::string Read(const std::string &aPath) {
    int fd = ::open(aPath.c_str(), O_RDONLY);
    if (fd < 0) throw OsError(errno, aPath);
    std::string data;
    char buf[65536];
    while (true) {
        ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0) {
            int err = errno;
            ::close(fd);
            throw OsError(err, aPath);
        }
        if (n == 0) break;
        data.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);
    return Decode(data, aPath);
}

std::vector<std::string> Lines(const std::string &aPath) {
    std::string text = Read(aPath);
    std::vector<std::string> out;
    size_t start = 0;
    while (start < text.size()) {
        size_t nl = text.find('\n', start);
        if (nl == std::string::npos) {
            out.push_back(text.substr(start));
            break;
        }
        out.push_back(text.substr(start, nl - start + 1));
        start = nl + 1;
    }
    return out;
}

bool IsOsError(const std::string &aType) {
    return aType == "OSError" || aType == "FileNotFoundError" || aType == "PermissionError" ||
           aType == "IsADirectoryError" || aType == "BadTextFile";
}

bool WriteAtomic(const std::string &aPath, const std::string &aText, std::string &aError) {
    std::string tmp = aPath + ".new";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        aError = std::strerror(errno);
        return false;
    }
    bool ok = ::write(fd, aText.data(), aText.size()) == static_cast<ssize_t>(aText.size()) && ::fsync(fd) == 0;
    if (!ok) aError = std::strerror(errno);
    ::close(fd);
    if (ok && std::rename(tmp.c_str(), aPath.c_str()) != 0) {
        aError = std::strerror(errno);
        ok = false;
    }
    if (!ok) {
        std::remove(tmp.c_str());
        return false;
    }
    size_t slash = aPath.find_last_of('/');
    std::string dir = slash == std::string::npos ? "." : (slash == 0 ? "/" : aPath.substr(0, slash));
    int dfd = ::open(dir.c_str(), O_RDONLY);
    if (dfd >= 0) {
        ::fsync(dfd);
        ::close(dfd);
    }
    return true;
}

}  // namespace textfile
}  // namespace neb
