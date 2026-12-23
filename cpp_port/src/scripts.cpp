#include "scripts.h"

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
#include "pyvalue.h"

namespace neb::scripts {

std::string FIRMWARE_DIR = "/home/alarm/QB_Nebulae_V2/Code/nebscripts/";
std::string USER_DIR = "/home/alarm/scripts/";
const std::vector<std::string> EXTENSIONS = {".sh", ".neb"};
const std::string UI_EXTENSION = ".ui";
const std::string STATUS_MARKER = "nebulae-status";

namespace {

const std::map<std::string, std::function<bool()>> UI_STATES = {
    {"wifi", [] { return configSettings().wifiOn(); }},
    {"power_regulator", [] { return configSettings().powerRegulator() != "off"; }},
    {"no_pwm", [] { return configSettings().noPwm(); }},
    {"led_stagger", [] { return configSettings().ledStagger(); }},
    {"services_quiet", [] { return configSettings().servicesQuiet(); }},
    {"gate_interrupts", [] { return configSettings().gateInterrupts(); }},
    {"nebio_fast_gpio", [] { return configSettings().nebioFastGpio(); }}};

std::string shellLine(const std::vector<std::string> &command) {
    std::string line;
    for (auto &arg : command) line += (line.empty() ? "\"" : " \"") + arg + "\"";
    return line;
}

int exitCode(int status) {
#ifdef _WIN32
    return status;
#else
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

// A shell command on a thread of its own, done when it returns.
class SystemProcess : public Process {
public:
    explicit SystemProcess(std::string line) {
        auto done = done_;
        thread_ = std::thread([line = std::move(line), done] {
            std::system(line.c_str());
            *done = true;
        });
    }
    ~SystemProcess() override {
        if (thread_.joinable()) thread_.detach();
    }
    bool done() override { return *done_; }
    void wait() override {
        if (thread_.joinable()) thread_.join();
    }

private:
    std::shared_ptr<std::atomic<bool>> done_ = std::make_shared<std::atomic<bool>>(false);
    std::thread thread_;
};

}  // namespace

std::function<std::shared_ptr<Process>(const std::vector<std::string> &)> popen =
    [](const std::vector<std::string> &command) -> std::shared_ptr<Process> {
    return std::make_shared<SystemProcess>(shellLine(command));
};

// The shell has no timeout: a status call that hangs keeps its thread.
std::function<std::optional<int>(const std::vector<std::string> &, double)> runStatus =
    [](const std::vector<std::string> &command, double) -> std::optional<int> {
    int status = std::system(shellLine(command).c_str());
    if (status == -1) return std::nullopt;
    return exitCode(status);
};

std::function<void(std::function<void()>)> startThread = [](std::function<void()> target) {
    std::thread(std::move(target)).detach();
};

}  // namespace neb::scripts

namespace neb {

namespace fs = std::filesystem;

namespace {

std::string basename(const std::string &path) { return fs::path(path).filename().string(); }

std::string stem(const std::string &path) {
    std::string name = basename(path);
    size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

bool endsWith(const std::string &s, const std::string &end) {
    return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}

std::string upper(std::string s) {
    for (auto &c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// By the number in front (10_ after 9_), then by name.
std::tuple<double, std::string, bool> order(const std::string &path) {
    std::string name = basename(path);
    std::string number = name.substr(0, name.find('_'));
    bool digits = !number.empty() && std::all_of(number.begin(), number.end(), [](unsigned char c) {
        return std::isdigit(c);
    });
    double n = digits ? std::stod(number) : std::numeric_limits<double>::infinity();
    return {n, upper(name), !name.empty() && std::islower(static_cast<unsigned char>(name[0]))};
}

}  // namespace

ScriptHandler::ScriptHandler() {
    auto ui = scripts::EXTENSIONS;
    ui.push_back(scripts::UI_EXTENSION);
    files = find(scripts::FIRMWARE_DIR, ui);
    auto user = find(scripts::USER_DIR, scripts::EXTENSIONS);
    files.insert(files.end(), user.begin(), user.end());
    fileCount = static_cast<long long>(files.size());
    states_.assign(files.size(), scripts::NO_STATE);
    for (auto &f : files) has_status_.push_back(hasStatus(f));
}

std::vector<std::string> ScriptHandler::find(const std::string &directory, const std::vector<std::string> &extensions) {
    std::vector<std::string> out;
    for (auto &ext : extensions) {
        auto found = globEnding(directory, ext);
        out.insert(out.end(), found.begin(), found.end());
    }
    std::stable_sort(out.begin(), out.end(), [](const std::string &a, const std::string &b) { return order(a) < order(b); });
    return out;
}

bool ScriptHandler::hasStatus(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string head(4096, '\0');
    f.read(&head[0], static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<size_t>(f.gcount()));
    return head.find(scripts::STATUS_MARKER) != std::string::npos;
}

size_t ScriptHandler::at(long long idx) const {
    long long n = static_cast<long long>(files.size());
    if (idx < -n) throw PyError("IndexError", "list index out of range");
    return static_cast<size_t>(idx < 0 ? n + idx : idx);
}

std::string ScriptHandler::getFilename(long long idx) const {
    if (idx >= fileCount) return "";
    return stem(files[at(idx)]);
}

std::optional<std::string> ScriptHandler::uiMode(long long idx) const {
    if (idx < fileCount && endsWith(files[at(idx)], scripts::UI_EXTENSION)) {
        std::string name = getFilename(idx);
        size_t underscore = name.find('_');
        return underscore == std::string::npos ? name : name.substr(underscore + 1);
    }
    return std::nullopt;
}

std::vector<std::string> ScriptHandler::command(long long idx, const std::vector<std::string> &args) const {
    const std::string &path = files[at(idx)];
    std::vector<std::string> out;
    if (endsWith(path, ".sh")) out.push_back("/bin/bash");
    out.push_back(path);
    out.insert(out.end(), args.begin(), args.end());
    return out;
}

void ScriptHandler::run(long long idx) {
    if (idx >= fileCount || uiMode(idx)) return;
    std::string name = getFilename(idx);
    auto it = running_.find(idx);
    if (it != running_.end() && it->second && !it->second->done()) {
        NLOG(log_, INFO, "Script %s is still running, not started again", name.c_str());
        return;
    }
    NLOG(log_, INFO, "Running script %s", files[at(idx)].c_str());
    try {
        std::vector<std::string> cmd = {"systemd-cat", "-t", "nebscript-" + name};
        auto script = command(idx);
        cmd.insert(cmd.end(), script.begin(), script.end());
        auto proc = scripts::popen(cmd);
        running_[idx] = proc;
        scripts::startThread([this, proc] {
            proc->wait();
            readAll();
        });
    } catch (const PyError &e) {
        NLOG(log_, ERROR, "Could not run script %s: %s", name.c_str(), e.what());
    }
}

int ScriptHandler::state(long long idx) {
    std::lock_guard<std::mutex> lock(lock_);
    return idx < fileCount ? states_[at(idx)] : scripts::NO_STATE;
}

void ScriptHandler::refresh() {
    scripts::startThread([this] { readAll(); });
}

void ScriptHandler::readAll() {
    for (long long idx = 0; idx < fileCount; ++idx) {
        if (!has_status_[static_cast<size_t>(idx)]) continue;
        int s = readStatus(idx);
        std::lock_guard<std::mutex> lock(lock_);
        states_[static_cast<size_t>(idx)] = s;
    }
}

int ScriptHandler::readStatus(long long idx) {
    auto mode = uiMode(idx);
    if (mode) {
        auto it = scripts::UI_STATES.find(*mode);
        if (it == scripts::UI_STATES.end()) return scripts::NO_STATE;
        return it->second() ? scripts::ON : scripts::OFF;
    }
    auto code = scripts::runStatus(command(idx, {"status"}), scripts::STATUS_TIMEOUT_S);
    if (!code) return scripts::NO_STATE;
    if (*code == 0) return scripts::ON;
    if (*code == 1) return scripts::OFF;
    return scripts::NO_STATE;
}

}  // namespace neb
