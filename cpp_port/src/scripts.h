// scripts.py: the configsettings page. A script runs as root in the
// background, output in journalctl -t nebscript-<name>. Scripts containing
// STATUS_MARKER are asked "<script> status" for their LED: exit 0 = on, 1 = off.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "classlogger.h"
#include "filehandler.h"

namespace neb::scripts {

extern std::string FIRMWARE_DIR;
extern std::string USER_DIR;
extern const std::vector<std::string> EXTENSIONS;  // .neb: any executable
// .ui: handled by ui.py, mode from the name: 6_led_dim.ui -> "led_dim".
extern const std::string UI_EXTENSION;
constexpr double STATUS_TIMEOUT_S = 2.0;
extern const std::string STATUS_MARKER;

constexpr int ON = 1;
constexpr int OFF = 0;
constexpr int NO_STATE = -1;

// A started script (subprocess.Popen).
class Process {
public:
    virtual ~Process() = default;
    virtual bool done() = 0;  // poll() is not None
    virtual void wait() = 0;
};

// How scripts run; the tests and the simulator replace them.
// popen: PyError OSError when it cannot start.
extern std::function<std::shared_ptr<Process>(const std::vector<std::string> &command)> popen;
// subprocess.run(..., timeout): the exit code, nullopt on OSError or timeout.
extern std::function<std::optional<int>(const std::vector<std::string> &command, double timeout)> runStatus;
// threading.Thread(target=..., daemon=True).start()
extern std::function<void(std::function<void()>)> startThread;

}  // namespace neb::scripts

namespace neb {

class ScriptHandler : public FileList {
public:
    ScriptHandler();

    long long numFiles() const override { return fileCount; }
    std::string getFilename(long long idx) const override;  // "" past the end (Python: None)
    long long getIndex(const std::string &) const override { return -1; }
    std::optional<std::string> uiMode(long long idx) const;
    std::vector<std::string> command(long long idx, const std::vector<std::string> &args = {}) const;
    void run(long long idx);
    int state(long long idx);
    // Not polled: each status call was heard in the audio.
    void startPolling() { refresh(); }
    void stopPolling() {}
    void refresh();
    void readAll();
    int readStatus(long long idx);

    std::vector<std::string> files;
    long long fileCount = 0;

private:
    static std::vector<std::string> find(const std::string &directory, const std::vector<std::string> &extensions);
    static bool hasStatus(const std::string &path);
    size_t at(long long idx) const;  // Python index (negative from the end)

    std::vector<int> states_;
    std::vector<bool> has_status_;
    std::map<long long, std::shared_ptr<scripts::Process>> running_;
    std::mutex lock_;
    Logger log_{"ScriptHandler"};
};

}  // namespace neb
