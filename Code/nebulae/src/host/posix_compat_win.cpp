#include "host/posix_compat.h"

#include <windows.h>

#include <string>

int statvfs(const char *aPath, struct statvfs *aSt) {
    ULARGE_INTEGER free{};
    if (!GetDiskFreeSpaceExA(aPath, &free, nullptr, nullptr)) return -1;
    aSt->f_bsize = 1;
    aSt->f_bfree = free.QuadPart;
    return 0;
}

void *OpenLibrary(const char *aPath) {
    std::string dir(aPath);
    size_t slash = dir.find_last_of("\\/");
    if (slash != std::string::npos) SetDllDirectoryA(dir.substr(0, slash).c_str());
    return reinterpret_cast<void *>(LoadLibraryA(aPath));
}

void *LibrarySymbol(void *aLibrary, const char *aName) {
    return reinterpret_cast<void *>(GetProcAddress(static_cast<HMODULE>(aLibrary), aName));
}

void CloseLibrary(void *aLibrary) { FreeLibrary(static_cast<HMODULE>(aLibrary)); }
