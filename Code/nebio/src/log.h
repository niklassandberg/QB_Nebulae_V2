// log.h - minimal logging for nebio. Goes to stderr, which ends up in the
// nebulae.service journal next to Nebulae's log. "<6>" / "<3>" in front is
// the syslog priority (info / error): the journal stores it as the level of
// the line ("journalctl -u nebulae -p err") and removes it. Not on a
// terminal (nebio tools, Nebulae started by hand), where it would show.
#pragma once

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <unistd.h>

namespace nebio {

void SetLastError(const std::string &aMsg);
const char *LastError();

inline const char *LogPrefix(int aPrio) {
    static const bool sJournal = !isatty(STDERR_FILENO);
    if (!sJournal)
        return "";
    return aPrio <= 3 ? "<3>" : "<6>";
}

inline void LogLine(int aPrio, const char *aLevel, const char *aFmt, va_list aAp) {
    static std::mutex sMutex;
    std::lock_guard<std::mutex> lock(sMutex);
    std::fprintf(stderr, "%s[nebio] %s: ", LogPrefix(aPrio), aLevel);
    std::vfprintf(stderr, aFmt, aAp);
    std::fputc('\n', stderr);
    std::fflush(stderr);
}

inline void LogInfo(const char *aFmt, ...) {
    va_list ap;
    va_start(ap, aFmt);
    LogLine(6, "INFO", aFmt, ap);
    va_end(ap);
}

inline void LogError(const char *aFmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, aFmt);
    std::vsnprintf(buf, sizeof(buf), aFmt, ap);
    va_end(ap);
    SetLastError(buf);
    std::fprintf(stderr, "%s[nebio] ERROR: %s\n", LogPrefix(3), buf);
    std::fflush(stderr);
}

}  // namespace nebio
