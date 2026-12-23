#include "posix_compat.h"

#include <windows.h>

int statvfs(const char *path, struct statvfs *st) {
    ULARGE_INTEGER free{};
    if (!GetDiskFreeSpaceExA(path, &free, nullptr, nullptr)) return -1;
    st->f_bsize = 1;
    st->f_bfree = free.QuadPart;
    return 0;
}
