#include "util/classlogger.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>

#include "config/configsettings.h"

namespace neb {

int JournalPriority(int aLevelno) {
    if (aLevelno >= CRITICAL) return 2;
    if (aLevelno >= ERROR) return 3;
    if (aLevelno >= WARNING) return 4;
    if (aLevelno >= INFO) return 6;
    return 7;
}

std::string LevelName(int aLevelno) {
    switch (aLevelno) {
    case DEBUG: return "DEBUG";
    case STATS: return "STATS";
    case INFO: return "INFO";
    case WARNING: return "WARNING";
    case ERROR: return "ERROR";
    case CRITICAL: return "CRITICAL";
    case 0: return "NOTSET";
    }
    return "Level " + std::to_string(aLevelno);
}

int LevelNumber(const std::string &aName) {
    for (int l : {DEBUG, STATS, INFO, WARNING, ERROR, CRITICAL})
        if (LevelName(l) == aName) return l;
    if (aName == "WARN") return WARNING;
    if (aName == "FATAL") return CRITICAL;
    if (aName == "NOTSET") return 0;
    return -1;
}

std::string JournalFormat(int aLevelno, const std::string &aPathname, int aLineno,
                          const std::string &aMessage, bool aJournal) {
    size_t slash = aPathname.find_last_of('/');
    std::string filename = slash == std::string::npos ? aPathname : aPathname.substr(slash + 1);
    std::string text = LevelName(aLevelno) + " [" + filename + ":" + std::to_string(aLineno) + "]: " + aMessage;
    if (!aJournal) return text;
    // str.splitlines(): no empty last line for a trailing newline.
    std::string prefix = "<" + std::to_string(JournalPriority(aLevelno)) + ">";
    std::vector<std::string> lines;
    size_t start = 0;
    while (start < text.size()) {
        size_t nl = text.find_first_of("\r\n", start);
        if (nl == std::string::npos) {
            lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, nl - start));
        start = nl + ((text[nl] == '\r' && nl + 1 < text.size() && text[nl + 1] == '\n') ? 2 : 1);
    }
    std::string out;
    for (size_t k = 0; k < lines.size(); ++k) {
        if (k) out += "\n";
        out += prefix + lines[k];
    }
    return out;
}

static int gLevel = -2;  // -2: not read yet
static std::mutex gMutex;

int Logger::RootLevel() {
    std::lock_guard<std::mutex> lock(gMutex);
    if (gLevel == -2) {
        const char *env = std::getenv("NEB_LOG_LEVEL");
        std::string name = env && *env ? env : TheConfigSettings().LogLevelName();
        for (auto &c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        int l = LevelNumber(name);
        gLevel = l < 0 ? INFO : l;
    }
    return gLevel;
}

void Logger::SetRootLevel(int aLevel) {
    std::lock_guard<std::mutex> lock(gMutex);
    gLevel = aLevel;
}

void Logger::Log(int aLevel, const char *aFile, int aLine, const char *aFmt, ...) const {
    if (aLevel < RootLevel()) return;
    char buf[2048];
    va_list ap;
    va_start(ap, aFmt);
    std::vsnprintf(buf, sizeof buf, aFmt, ap);
    va_end(ap);
    static const bool kJournal = !isatty(STDERR_FILENO);
    std::string text = JournalFormat(aLevel, aFile, aLine, buf, kJournal);
    std::lock_guard<std::mutex> lock(gMutex);
    std::fprintf(stderr, "%s\n", text.c_str());
}

}  // namespace neb
