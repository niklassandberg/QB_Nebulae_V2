// NEB_ASSERT: a bug in Nebulae itself, a name or index only our own code gives
// (instrument files and OSC are checked where they are read). The place and the
// value go to the journal and the stick (neb_error.txt, with the last log
// lines), then Nebulae stops and systemd starts it again.
// Always on, also in release builds (unlike assert()).
#pragma once

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "util/fatal.h"

#define NEB_ASSERT(aCond, aFmt, ...) \
    do { \
        if (!(aCond)) neb::AssertFailed(__FILE__, __LINE__, #aCond, aFmt, ##__VA_ARGS__); \
    } while (0)

namespace neb {

// Tests only: called instead of the stop (the scenario runner reports the
// error the scenario expects).
inline void (*gAssertHook)(const std::string &aWhat) = nullptr;

[[noreturn]] inline void AssertFailed(const char *aFile, int aLine, const char *aCond, const char *aFmt, ...)
    __attribute__((format(printf, 4, 5)));

inline void AssertFailed(const char *aFile, int aLine, const char *aCond, const char *aFmt, ...) {
    char what[512];
    va_list args;
    va_start(args, aFmt);
    std::vsnprintf(what, sizeof what, aFmt, args);
    va_end(args);
    if (gAssertHook) gAssertHook(what);
    // A second one while this one is reported (another thread, or the report
    // itself): stop at once.
    static std::atomic<bool> sReporting{false};
    if (!sReporting.exchange(true)) {
        const char *file = std::strrchr(aFile, '/');
        fatal::ReportOnStick({std::string("Nebulae stopped: bug: ") + what,
                              std::string("at ") + (file ? file + 1 : aFile) + ":" + std::to_string(aLine) + " (" + aCond + " is false)",
                              "Nebulae starts again by itself."});
    }
    std::fflush(nullptr);
    std::abort();
}

}  // namespace neb
