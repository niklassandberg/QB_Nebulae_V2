// The POSIX calls the port uses that Windows (MinGW: the desktop simulator)
// lacks or names differently.
#pragma once

#ifdef _WIN32
#include <direct.h>
#include <io.h>

inline int fsync(int fd) { return _commit(fd); }
inline int mkdir(const char *path, int) { return _mkdir(path); }

struct statvfs {
    unsigned long long f_bsize = 0, f_bfree = 0;
};
// posix_compat_win.cpp: <windows.h> stays out of the port's headers.
int statvfs(const char *path, struct statvfs *st);
#else
#include <sys/statvfs.h>
#endif
