// The POSIX calls the port uses that Windows (MinGW: the instrument tester)
// lacks or names differently.
#pragma once

#include <cstdio>
#include <ctime>

#ifdef _WIN32
#include <direct.h>
#include <io.h>

inline int fsync(int fd) { return _commit(fd); }
inline FILE *popen(const char *command, const char *mode) { return _popen(command, mode); }
inline int pclose(FILE *pipe) { return _pclose(pipe); }
inline std::tm *gmtime_r(const std::time_t *t, std::tm *out) { return gmtime_s(out, t) == 0 ? out : nullptr; }
inline int mkdir(const char *path, int) { return _mkdir(path); }

struct statvfs {
    unsigned long long f_bsize = 0, f_bfree = 0;
};
// posix_compat_win.cpp: <windows.h> stays out of the port's headers.
int statvfs(const char *path, struct statvfs *st);
// The library's own DLLs next to it are found too.
void *OpenLibrary(const char *aPath);
void *LibrarySymbol(void *aLibrary, const char *aName);
void CloseLibrary(void *aLibrary);
#else
#include <dlfcn.h>
#include <sys/statvfs.h>

inline void *OpenLibrary(const char *aPath) { return dlopen(aPath, RTLD_NOW | RTLD_LOCAL); }
inline void *LibrarySymbol(void *aLibrary, const char *aName) { return dlsym(aLibrary, aName); }
inline void CloseLibrary(void *aLibrary) { dlclose(aLibrary); }
#endif
