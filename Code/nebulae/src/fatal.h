// A text file that is not UTF-8 stops Nebulae. Red LEDs
// (nebulae_leds.sh), a report on the stick, an instrument's files taken out
// (deleted on the Pi, renamed .bad on the stick), exit code 3. Only with
// gEnabled; otherwise the file only counts as unreadable.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace neb {
namespace fatal {

extern bool gEnabled;
extern int gExitCode;
extern std::string gMarker;
extern std::string gStick;   // ends with "/"
extern std::string gReport;
extern std::string gScripts;
extern int gJournalLines;

// nebconfig.INSTR_DIRS, in its order.
struct InstrDir {
    std::string bank, folder, ext;  // folder ends with "/"
};
extern std::vector<InstrDir> gInstrDirs;

// What the tests replace. exit must not return.
struct Backend {
    std::function<void(const std::string &)> log;
    std::function<std::string()> now;
    std::function<void()> stopNebio;
    std::function<bool()> stickMounted;
    std::function<std::string(const std::vector<std::string> &)> run;
    std::function<void(int)> exit;
};
Backend &TheBackend();

// Stops Nebulae when enabled; without (the tests, the build step) it returns,
// and the file counts as unreadable.
void BadFile(const std::string &aPath, size_t aPos);

// A problem that does not stop Nebulae, reported as BadFile's: in the journal,
// and (when enabled) on the stick.
void ReportOnStick(const std::vector<std::string> &aReport);

// (bank, name) when path is an instrument's file on the Pi or the stick.
std::optional<std::pair<std::string, std::string>> InstrumentOf(const std::string &aPath);

}  // namespace fatal
}  // namespace neb
