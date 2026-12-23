#include "posix_compat.h"

#include <windows.h>

#include <string>

int statvfs(const char *path, struct statvfs *st) {
    ULARGE_INTEGER free{};
    if (!GetDiskFreeSpaceExA(path, &free, nullptr, nullptr)) return -1;
    st->f_bsize = 1;
    st->f_bfree = free.QuadPart;
    return 0;
}

void *openLibrary(const char *path) {
    std::string dir(path);
    size_t slash = dir.find_last_of("\/");
    if (slash != std::string::npos) SetDllDirectoryA(dir.substr(0, slash).c_str());
    return reinterpret_cast<void *>(LoadLibraryA(path));
}

void *librarySymbol(void *library, const char *name) {
    return reinterpret_cast<void *>(GetProcAddress(static_cast<HMODULE>(library), name));
}

void closeLibrary(void *library) { FreeLibrary(static_cast<HMODULE>(library)); }
