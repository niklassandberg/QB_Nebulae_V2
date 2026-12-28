// The configsettings page. A script runs as root in the
// background, output in journalctl -t nebscript-<name>. Scripts containing
// kStatusMarker are asked "<script> status" for their LED: exit 0 = on, 1 = off.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "host/filehandler.h"
#include "util/classlogger.h"

namespace neb::scripts {

extern std::string gFirmwareDir;
extern std::string gUserDir;
extern const std::vector<std::string> kExtensions;  // .neb: any executable
// .ui: handled by the UI (ui.cpp), mode from the name: 6_led_dim.ui -> "led_dim".
extern const std::string kUiExtension;
constexpr double kStatusTimeoutS = 2.0;
extern const std::string kStatusMarker;

constexpr int kOn = 1;
constexpr int kOff = 0;
constexpr int kNoState = -1;

// A started script (subprocess.Popen).
class Process {
public:
    virtual ~Process() = default;
    virtual bool Done() = 0;  // the process has ended
    virtual void Wait() = 0;
};

// How scripts run; the tests and the instrument tester replace them.
extern std::function<std::shared_ptr<Process>(const std::vector<std::string> &aCommand)> gPopen;
// Runs a command with a timeout: the exit code, nullopt when it cannot
// start or times out.
extern std::function<std::optional<int>(const std::vector<std::string> &aCommand, double aTimeout)> gRunStatus;
// Runs a function in a detached thread.
extern std::function<void(std::function<void()>)> gStartThread;

}  // namespace neb::scripts

namespace neb {

class ScriptHandler : public FileList {
public:
    ScriptHandler();

    long long NumFiles() const override { return mFileCount; }
    std::string GetFilename(long long aIdx) const override;  // "" past the end
    long long GetIndex(const std::string &) const override { return -1; }
    std::optional<std::string> UiMode(long long aIdx) const;
    std::vector<std::string> Command(long long aIdx, const std::vector<std::string> &aArgs = {}) const;
    void Run(long long aIdx);
    int State(long long aIdx);
    // Not polled: each status call was heard in the audio.
    void StartPolling() { Refresh(); }
    void StopPolling() {}
    void Refresh();
    void ReadAll();
    int ReadStatus(long long aIdx);

    std::vector<std::string> mFiles;
    long long mFileCount = 0;

private:
    static std::vector<std::string> Find(const std::string &aDirectory, const std::vector<std::string> &aExtensions);
    static bool HasStatus(const std::string &aPath);
    size_t At(long long aIdx) const;  // 0 .. the number of files - 1

    std::vector<int> mStates;
    std::vector<bool> mHasStatus;
    std::map<long long, std::shared_ptr<scripts::Process>> mRunning;
    std::mutex mLock;
    Logger mLog{"ScriptHandler"};
};

}  // namespace neb
