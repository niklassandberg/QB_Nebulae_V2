#include "scripts.h"
#include "nebassert.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <thread>
#include <tuple>

#ifndef _WIN32
#include <sys/wait.h>
#endif

#include "configsettings.h"
#include "textnum.h"

namespace neb::scripts {

std::string gFirmwareDir = "/home/alarm/QB_Nebulae_V2/Code/nebscripts/";
std::string gUserDir = "/home/alarm/scripts/";
const std::vector<std::string> kExtensions = {".sh", ".neb"};
const std::string kUiExtension = ".ui";
const std::string kStatusMarker = "nebulae-status";

namespace {

const std::map<std::string, std::function<bool()>> kUiStates = {
    {"wifi", [] { return TheConfigSettings().WifiOn(); }},
    {"web_server", [] { return TheConfigSettings().WebServer(); }},
    {"power_regulator", [] { return TheConfigSettings().PowerRegulator() != "off"; }},
    {"no_pwm", [] { return TheConfigSettings().NoPwm(); }},
    {"led_stagger", [] { return TheConfigSettings().LedStagger(); }},
    {"services_quiet", [] { return TheConfigSettings().ServicesQuiet(); }},
    {"gate_interrupts", [] { return TheConfigSettings().GateInterrupts(); }},
    {"nebio_fast_gpio", [] { return TheConfigSettings().NebioFastGpio(); }}};

std::string ShellLine(const std::vector<std::string> &aCommand) {
    std::string line;
    for (auto &arg : aCommand) line += (line.empty() ? "\"" : " \"") + arg + "\"";
    return line;
}

int ExitCode(int aStatus) {
#ifdef _WIN32
    return aStatus;
#else
    return WIFEXITED(aStatus) ? WEXITSTATUS(aStatus) : -1;
#endif
}

// A shell command on a thread of its own, done when it returns.
class SystemProcess : public Process {
public:
    explicit SystemProcess(std::string aLine) {
        auto done = mDone;
        mThread = std::thread([line = std::move(aLine), done] {
            std::system(line.c_str());
            *done = true;
        });
    }
    ~SystemProcess() override {
        if (mThread.joinable()) mThread.detach();
    }
    bool Done() override { return *mDone; }
    void Wait() override {
        if (mThread.joinable()) mThread.join();
    }

private:
    std::shared_ptr<std::atomic<bool>> mDone = std::make_shared<std::atomic<bool>>(false);
    std::thread mThread;
};

}  // namespace

std::function<std::shared_ptr<Process>(const std::vector<std::string> &)> gPopen =
    [](const std::vector<std::string> &aCommand) -> std::shared_ptr<Process> {
    return std::make_shared<SystemProcess>(ShellLine(aCommand));
};

// The shell has no timeout: a status call that hangs keeps its thread.
std::function<std::optional<int>(const std::vector<std::string> &, double)> gRunStatus =
    [](const std::vector<std::string> &aCommand, double) -> std::optional<int> {
    int status = std::system(ShellLine(aCommand).c_str());
    if (status == -1) return std::nullopt;
    return ExitCode(status);
};

std::function<void(std::function<void()>)> gStartThread = [](std::function<void()> aTarget) {
    std::thread(std::move(aTarget)).detach();
};

}  // namespace neb::scripts

namespace neb {

namespace fs = std::filesystem;

namespace {

std::string Basename(const std::string &aPath) { return fs::path(aPath).filename().string(); }

std::string Stem(const std::string &aPath) {
    std::string name = Basename(aPath);
    size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

bool EndsWith(const std::string &aS, const std::string &aEnd) {
    return aS.size() >= aEnd.size() && aS.compare(aS.size() - aEnd.size(), aEnd.size(), aEnd) == 0;
}

std::string Upper(std::string aS) {
    for (auto &c : aS) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return aS;
}

// By the number in front (10_ after 9_), then by name.
std::tuple<double, std::string, bool> Order(const std::string &aPath) {
    std::string name = Basename(aPath);
    std::string number = name.substr(0, name.find('_'));
    bool digits = !number.empty() && std::all_of(number.begin(), number.end(), [](unsigned char aC) {
        return std::isdigit(aC);
    });
    double n = digits ? std::stod(number) : std::numeric_limits<double>::infinity();
    return {n, Upper(name), !name.empty() && std::islower(static_cast<unsigned char>(name[0]))};
}

}  // namespace

ScriptHandler::ScriptHandler() {
    auto ui = scripts::kExtensions;
    ui.push_back(scripts::kUiExtension);
    files = Find(scripts::gFirmwareDir, ui);
    auto user = Find(scripts::gUserDir, scripts::kExtensions);
    files.insert(files.end(), user.begin(), user.end());
    fileCount = static_cast<long long>(files.size());
    mStates.assign(files.size(), scripts::kNoState);
    for (auto &f : files) mHasStatus.push_back(HasStatus(f));
}

std::vector<std::string> ScriptHandler::Find(const std::string &aDirectory, const std::vector<std::string> &aExtensions) {
    std::vector<std::string> out;
    for (auto &ext : aExtensions) {
        auto found = GlobEnding(aDirectory, ext);
        out.insert(out.end(), found.begin(), found.end());
    }
    std::stable_sort(out.begin(), out.end(), [](const std::string &aA, const std::string &aB) { return Order(aA) < Order(aB); });
    return out;
}

bool ScriptHandler::HasStatus(const std::string &aPath) {
    std::ifstream f(aPath, std::ios::binary);
    if (!f) return false;
    std::string head(4096, '\0');
    f.read(&head[0], static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<size_t>(f.gcount()));
    return head.find(scripts::kStatusMarker) != std::string::npos;
}

size_t ScriptHandler::At(long long aIdx) const {
    long long n = static_cast<long long>(files.size());
    NEB_ASSERT(aIdx >= -n, "script %lld of %lld", aIdx, n);
    return static_cast<size_t>(aIdx < 0 ? n + aIdx : aIdx);
}

std::string ScriptHandler::GetFilename(long long aIdx) const {
    if (aIdx >= fileCount) return "";
    return Stem(files[At(aIdx)]);
}

std::optional<std::string> ScriptHandler::UiMode(long long aIdx) const {
    if (aIdx < fileCount && EndsWith(files[At(aIdx)], scripts::kUiExtension)) {
        std::string name = GetFilename(aIdx);
        size_t underscore = name.find('_');
        return underscore == std::string::npos ? name : name.substr(underscore + 1);
    }
    return std::nullopt;
}

std::vector<std::string> ScriptHandler::Command(long long aIdx, const std::vector<std::string> &aArgs) const {
    const std::string &path = files[At(aIdx)];
    std::vector<std::string> out;
    if (EndsWith(path, ".sh")) out.push_back("/bin/bash");
    out.push_back(path);
    out.insert(out.end(), aArgs.begin(), aArgs.end());
    return out;
}

void ScriptHandler::Run(long long aIdx) {
    if (aIdx >= fileCount || UiMode(aIdx)) return;
    std::string name = GetFilename(aIdx);
    auto it = mRunning.find(aIdx);
    if (it != mRunning.end() && it->second && !it->second->Done()) {
        NLOG(mLog, INFO, "Script %s is still running, not started again", name.c_str());
        return;
    }
    NLOG(mLog, INFO, "Running script %s", files[At(aIdx)].c_str());
    try {
        std::vector<std::string> cmd = {"systemd-cat", "-t", "nebscript-" + name};
        auto script = Command(aIdx);
        cmd.insert(cmd.end(), script.begin(), script.end());
        auto proc = scripts::gPopen(cmd);
        mRunning[aIdx] = proc;
        scripts::gStartThread([this, proc] {
            proc->Wait();
            ReadAll();
        });
    } catch (const PyError &e) {
        NLOG(mLog, ERROR, "Could not run script %s: %s", name.c_str(), e.what());
    }
}

int ScriptHandler::State(long long aIdx) {
    std::lock_guard<std::mutex> lock(mLock);
    return aIdx < fileCount ? mStates[At(aIdx)] : scripts::kNoState;
}

void ScriptHandler::Refresh() {
    scripts::gStartThread([this] { ReadAll(); });
}

void ScriptHandler::ReadAll() {
    for (long long idx = 0; idx < fileCount; ++idx) {
        if (!mHasStatus[static_cast<size_t>(idx)]) continue;
        int s = ReadStatus(idx);
        std::lock_guard<std::mutex> lock(mLock);
        mStates[static_cast<size_t>(idx)] = s;
    }
}

int ScriptHandler::ReadStatus(long long aIdx) {
    auto mode = UiMode(aIdx);
    if (mode) {
        auto it = scripts::kUiStates.find(*mode);
        if (it == scripts::kUiStates.end()) return scripts::kNoState;
        return it->second() ? scripts::kOn : scripts::kOff;
    }
    auto code = scripts::gRunStatus(Command(aIdx, {"status"}), scripts::kStatusTimeoutS);
    if (!code) return scripts::kNoState;
    if (*code == 0) return scripts::kOn;
    if (*code == 1) return scripts::kOff;
    return scripts::kNoState;
}

}  // namespace neb
