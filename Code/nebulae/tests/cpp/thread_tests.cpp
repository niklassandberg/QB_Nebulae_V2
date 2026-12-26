// ConfigSettings under threads (tests/py/test_threads.py did the same with the
// originals): the job thread's syncCmdline beside setPowerRegulator, NebFile's
// threads writing requests, Nebulae taking them, setters beside getters.
// Build with -fsanitize=thread as well: the getters must not race the setters.
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "classlogger.h"
#include "configsettings.h"
#include "web_request.h"

using namespace neb;

namespace {

int gRounds = 400;
int gFailures = 0;
std::string gDir;
std::mutex gErrorsMutex;
std::vector<std::string> gErrors;

void Error(const std::string &aE) {
    std::lock_guard<std::mutex> lock(gErrorsMutex);
    gErrors.push_back(aE);
}

void Check(bool aOk, const std::string &aWhat) {
    if (aOk) return;
    std::printf("FAIL %s\n", aWhat.c_str());
    ++gFailures;
}

void CheckNoErrors(const std::string &aTest) {
    std::lock_guard<std::mutex> lock(gErrorsMutex);
    if (!gErrors.empty()) {
        std::printf("FAIL %s: %zu errors, first: %s\n", aTest.c_str(), gErrors.size(), gErrors[0].c_str());
        ++gFailures;
    }
    gErrors.clear();
}

void RunThreads(const std::vector<std::function<void()>> &aTargets) {
    std::vector<std::thread> threads;
    for (auto &t : aTargets) threads.emplace_back(t);
    for (auto &t : threads) t.join();
}

std::string ReadFile(const std::string &aPath) {
    std::ifstream f(aPath);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

void WriteFile(const std::string &aPath, const std::string &aText) { std::ofstream(aPath) << aText; }

const std::string kCmdline = "console=tty1 root=/dev/mmcblk0p2 rw rootwait";

void CmdlineJobAndPanel() {
    WriteFile(config::gCmdline, kCmdline + "\n");
    ConfigSettings c;
    c.mRunInBackgroundHook = [](const ConfigJob &) {};  // the scripts
    RunThreads({
        [&] {
            for (int i = 0; i < gRounds; ++i) try {
                    c.SyncCmdline();  // the job thread's applyAtStart job
                } catch (const std::exception &e) {
                    Error(std::string("syncCmdline: ") + e.what());
                }
        },
        [&] {
            for (int i = 0; i < gRounds; ++i) try {
                    c.SetPowerRegulator(i % 2 == 0 ? "nohlt" : "off");
                } catch (const std::exception &e) {
                    Error(std::string("setPowerRegulator: ") + e.what());
                }
        },
    });
    std::istringstream words(ReadFile(config::gCmdline));
    std::string w, rest;
    while (words >> w) rest += (rest.empty() ? "" : " ") + w;
    Check(rest == kCmdline, "cmdline is \"" + rest + "\"");
    Check(::access((config::gCmdline + ".new").c_str(), F_OK) != 0, "cmdline.txt.new left");
    CheckNoErrors("cmdline job and panel");
}

void WebRequestsOverlap() {
    std::vector<std::function<void()>> pages;
    for (int n = 1; n <= 6; ++n)
        pages.push_back([n] {
            for (int i = 0; i < gRounds; ++i) try {
                    WebWriteRequest({{"led_dim", "0." + std::to_string(n)},
                                          {"gate_holdoff_ms", std::to_string(i % 50)}});
                } catch (const std::exception &e) {
                    Error(std::string("writeRequest: ") + e.what());
                }
        });
    RunThreads(pages);
    CheckNoErrors("web requests overlap");
    Check(config::TakeRequest().size() == 2, "the request after overlapping saves");
}

void RequestTakenWhileWritten() {
    int lost = 0, trials = gRounds / 4;
    for (int trial = 0; trial < trials; ++trial) {
        std::vector<double> taken;
        std::atomic<bool> done{false};
        double last = trial % 90 + 0.5;
        auto take = [&] {
            auto r = config::TakeRequest();
            if (r.count("gate_holdoff_ms")) taken.push_back(*ParseDouble(r["gate_holdoff_ms"]));
        };
        RunThreads({
            [&] {
                for (int v = 0; v < 30; ++v) WebWriteRequest({{"gate_holdoff_ms", std::to_string(v) + ".1"}});
                WebWriteRequest({{"gate_holdoff_ms", std::to_string(last)}});
                done = true;
            },
            [&] {
                while (!done) take();
                take();
            },
        });
        if (taken.empty() || taken.back() != last) ++lost;
    }
    Check(lost == 0, "the last save was lost in " + std::to_string(lost) + " of " + std::to_string(trials) + " trials");
}

void SettingsFileAlwaysWhole() {
    ConfigSettings c;
    c.mRunInBackgroundHook = [](const ConfigJob &) {};
    std::atomic<bool> stop{false};
    std::atomic<int> bad{0};
    std::thread reader([&] {
        while (!stop) {
            std::string text = ReadFile(config::gConfigFile);
            int keys = 0;
            for (char ch : text) keys += ch == '=';
            if (keys && keys != 19) ++bad;
            // the getters beside the setters (ThreadSanitizer)
            if (c.LedDim() < 0 || c.GateHoldoffMs() < 0 || c.PowerRegulator().empty() || c.LogLevelName().empty())
                ++bad;
        }
    });
    RunThreads({
        [&] {
            for (int i = 0; i < gRounds; ++i) {
                c.SetLedDim(i % 100 / 100.0);
                c.SetNoPwm(i % 2 == 0);
            }
        },
        [&] {
            for (int i = 0; i < gRounds; ++i) {
                c.SetGateHoldoffMs(i % 100);
                c.SetNebioRates(1000 + i % 500);
            }
        },
    });
    stop = true;
    reader.join();
    Check(bad == 0, std::to_string(bad.load()) + " torn reads of the settings");
    CheckNoErrors("settings file always whole");
}

}  // namespace

int main() {
    if (const char *r = std::getenv("NEB_THREAD_ROUNDS")) gRounds = std::atoi(r);
    Logger::SetRootLevel(CRITICAL);
    char tmpl[] = "/tmp/nebport_threads_XXXXXX";
    gDir = ::mkdtemp(tmpl);
    config::gConfigFile = gDir + "/configsettings.txt";
    config::gRequestFile = gDir + "/config_request";
    config::gCmdline = gDir + "/cmdline.txt";
    config::gKernelHasNohlt = [] { return false; };

    CmdlineJobAndPanel();
    WebRequestsOverlap();
    RequestTakenWhileWritten();
    SettingsFileAlwaysWhole();

    std::system(("rm -rf '" + gDir + "'").c_str());
    std::printf("%s (%d failures)\n", gFailures ? "FAILED" : "all thread tests passed", gFailures);
    return gFailures ? 1 : 0;
}
