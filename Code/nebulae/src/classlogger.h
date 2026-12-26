// classlogger.py: log lines to stderr (the journal), "<N>" journal priority
// prefix on every line when stderr is not a terminal. Level: NEB_LOG_LEVEL,
// else log_level from configsettings.
#pragma once

#include <cstdarg>
#include <string>

namespace neb {

enum LogLevel { DEBUG = 10, STATS = 15, INFO = 20, WARNING = 30, ERROR = 40, CRITICAL = 50 };

int JournalPriority(int aLevelno);                 // _priority()
std::string LevelName(int aLevelno);               // logging.getLevelName()
int LevelNumber(const std::string &aName);         // -1: unknown
// JournalFormatter.format() of "%(levelname)s [%(filename)s:%(lineno)d]: %(message)s".
std::string JournalFormat(int aLevelno, const std::string &aPathname, int aLineno,
                          const std::string &aMessage, bool aJournal);

class Logger {
public:
    explicit Logger(std::string aName) : mName(std::move(aName)) {}
    void Log(int aLevel, const char *aFile, int aLine, const char *aFmt, ...) const
        __attribute__((format(printf, 5, 6)));
    const std::string &Name() const { return mName; }

    static int RootLevel();               // set once from NEB_LOG_LEVEL / configsettings
    static void SetRootLevel(int aLevel);  // tests

private:
    std::string mName;
};

}  // namespace neb

#define NLOG(logger, level, ...) (logger).Log((level), __FILE__, __LINE__, __VA_ARGS__)
