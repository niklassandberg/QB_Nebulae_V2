#include "pihost.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>

#include "configsettings.h"
#include "controlhandlerSC.h"
#include "fileloader.h"
#include "kernelswitch.h"
#include "nebio.h"
#include "pdconvert.h"
#include "settings.h"
#include "textfile.h"

extern char **environ;

namespace neb {

namespace fs = std::filesystem;

namespace {

// The stock rpi-proto driver plays only 48000 at the right speed; the
// patched one (Resources/kernel/0002-*) runs all four.
const char *PROTO_VERSION_FILE = "/sys/module/snd_soc_rpi_proto/version";
const std::vector<int> PROTO_RATES = {8000, 32000, 48000, 96000};

bool running(const char *pgrep) { return std::system(pgrep) == 0; }

std::string unit(const JackSettings &s) {
    return "jack@" + std::to_string(std::get<0>(s)) + "-" + std::to_string(std::get<1>(s)) + "-" +
           std::to_string(std::get<2>(s)) + ".service";
}

// An OSC message with one int, as nebulae.py packs it by hand.
void sendOscInt(int port, const std::string &address, int value) {
    std::string msg = address;
    msg.append(4 - msg.size() % 4, '\0');
    msg += std::string(",i\0\0", 4);
    uint32_t be = htonl(static_cast<uint32_t>(value));
    msg.append(reinterpret_cast<const char *>(&be), 4);
    int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) return;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(static_cast<uint16_t>(port));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::sendto(sock, msg.data(), msg.size(), 0, reinterpret_cast<sockaddr *>(&to), sizeof to);
    ::close(sock);
}

}  // namespace

PiHost::PiHost() : csound_([this](const std::string &line) { NLOG(log_, INFO, "%s", line.c_str()); }) {
    csound_.onPerformanceThread = [this] { setRealtime(); };
}

std::vector<std::string> PiHost::csoundAudioOptions() {
    return {"-iadc:hw:0,0", "-odac:hw:0,0", "-+rtaudio=alsa"};
}

bool PiHost::startCsound(const std::vector<std::string> &options, const std::string &orc,
                         const std::string &sco) {
    return csound_.load("libcsound64.so") && csound_.start(options, orc, sco);
}

// At normal priority even SCHED_IDLE threads interrupt the performance
// thread: dropouts on a Pi 3 while recording.
void PiHost::setRealtime() {
    int prio = static_cast<int>(configSettings().csoundRtPriority());
    if (prio == 0) return;
    sched_param param{};
    param.sched_priority = prio;
    int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &param);
    if (err == 0)
        NLOG(log_, INFO, "Csound thread: real-time priority %d (SCHED_FIFO)", prio);
    else
        NLOG(log_, ERROR, "Csound thread: no real-time priority: %s", std::strerror(err));
}

std::vector<std::string> PiHost::pdCommand(const std::string &patch) {
    std::vector<std::string> cmd = {"pd", "-jack", "-rt", "-callback", "-nogui"};
    for (const char *lib : {"else", "cyclone"}) {
        std::string libDir = std::string("/usr/lib/pd/extra/") + lib;
        std::error_code ec;
        if (fs::is_directory(libDir, ec)) cmd.insert(cmd.end(), {"-path", libDir, "-lib", lib});
    }
    cmd.push_back(pdconvert::forNebulae(patch));
    return cmd;
}

bool PiHost::startProcess(const std::vector<std::string> &command) {
    std::vector<char *> argv;
    for (auto &word : command) argv.push_back(const_cast<char *>(word.c_str()));
    argv.push_back(nullptr);
    pid_t pid;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) return false;
    engine_ = pid;
    return true;
}

bool PiHost::processRunning() {
    if (engine_ < 0) return false;
    if (waitpid(engine_, nullptr, WNOHANG) == 0) return true;
    engine_ = -1;
    return false;
}

// terminate(), after 4 s kill().
void PiHost::stopProcess() {
    if (!processRunning()) return;
    kill(engine_, SIGTERM);
    for (int i = 0; i < 40; ++i) {
        if (waitpid(engine_, nullptr, WNOHANG) != 0) {
            engine_ = -1;
            return;
        }
        usleep(100000);
    }
    NLOG(log_, ERROR, "The engine did not stop in time, killing it");
    kill(engine_, SIGKILL);
    waitpid(engine_, nullptr, 0);
    engine_ = -1;
}

bool PiHost::udpPortBusy(int port) {
    char local[16];
    std::snprintf(local, sizeof local, ":%04X", port);
    return udpTableHasPort("/proc/net/udp", local) || udpTableHasPort("/proc/net/udp6", local);
}

// A scsynth killed by jackd is never rebooted by sclang: the next SC
// instrument would stay silent.
void PiHost::quitScsynth() {
    if (!running("pgrep -x scsynth > /dev/null")) return;
    NLOG(log_, INFO, "scsynth still runs on jackd: asking sclang to quit it");
    sendOscInt(SCLANG_PORT, "/sclang/quit", 0);
    for (int i = 0; i < 50; ++i) {
        if (!running("pgrep -x scsynth > /dev/null")) return;
        usleep(100000);
    }
    NLOG(log_, WARNING, "scsynth did not quit within 5 s");
}

std::vector<int> PiHost::cardRates() {
    try {
        if (strip(textfile::read(PROTO_VERSION_FILE)) == "nebulae-rates-1") return PROTO_RATES;
    } catch (const PyError &) {
    }
    return {DEFAULT_SAMPLE_RATE};
}

std::optional<JackSettings> PiHost::runningJack() {
    std::istringstream out(commandOutput(
        "systemctl list-units --plain --no-legend --state=active 'jack@*.service' 2>/dev/null"));
    std::string line;
    while (std::getline(out, line)) {
        std::istringstream words(line);
        std::string name;
        words >> name;
        const std::string head = "jack@", tail = ".service";
        if (name.compare(0, head.size(), head) != 0 || name.size() <= head.size() + tail.size() ||
            name.compare(name.size() - tail.size(), tail.size(), tail) != 0)
            continue;
        std::vector<int> values;
        std::istringstream fields(name.substr(head.size(), name.size() - head.size() - tail.size()));
        std::string field;
        while (std::getline(fields, field, '-')) {
            auto v = pyInt(field);
            if (!v) return std::nullopt;
            values.push_back(static_cast<int>(*v));
        }
        if (values.empty()) return std::nullopt;
        return JackSettings{values[0], values.size() > 1 ? values[1] : DEFAULT_NPERIODS,
                            values.size() > 2 ? values[2] : DEFAULT_SAMPLE_RATE};
    }
    return std::nullopt;
}

void PiHost::startJack(const JackSettings &settings) {
    auto current = runningJack();
    if (current == settings) return;
    if (current || running("pgrep jackd > /dev/null 2>&1")) {
        NLOG(log_, INFO, "jackd %s -> %s: restarting jackd", current ? unit(*current).c_str() : "running",
             unit(settings).c_str());
        quitScsynth();
        stopJack();
        waitForJackToDie();
    }
    NLOG(log_, DEBUG, "starting %s", unit(settings).c_str());
    std::system(("systemctl start " + unit(settings)).c_str());
}

// Until jackd takes clients, not only runs: a Pd started earlier gives up
// ("couldn't connect to server") and stays silent. jack_wait is in
// jack-example-tools.
void PiHost::waitForJackToStart() {
    const int timeout = 10;
    double start = clock().time();
    if (std::system(("jack_wait -w -t " + std::to_string(timeout) + " > /dev/null 2>&1").c_str()) == 0)
        NLOG(log_, INFO, "jackd takes clients after %.2f s", clock().time() - start);
    else
        NLOG(log_, ERROR, "jackd does not take clients after %d s", timeout);
}

void PiHost::stopJack() { std::system("systemctl stop 'jack@*.service'"); }

void PiHost::waitForJackToDie() {
    int count = 0;
    while (running("pgrep jackd > /dev/null 2>&1")) {
        if (++count > 10) {
            stopJack();
            NLOG(log_, ERROR, "Error in wait_for_jack_to_die(): jackd did not die within 2 seconds");
            return;
        }
        usleep(200000);
        NLOG(log_, DEBUG, "jackd has not died yet...");
    }
}

// Csound opens the card itself.
void PiHost::leaveJack() {
    stopJack();
    waitForJackToDie();
}

void PiHost::reloadFiles() { FileLoader().reload(); }

// The stick's copy of the instruments replaces the device's: the one just
// chosen stays even when the stick no longer has it.
void PiHost::reloadKeeping(const std::string &bank, const std::string &name) {
    std::string path = instrumentPath(bank, name);
    FileLoader floader;
    std::string kept = floader.copyFileInternaly(path, "/tmp/");
    nebio::led_animation_stop();
    floader.reload();
    nebio::led_animation("loading", "rainbow");
    std::error_code ec;
    if (!fs::exists(path, ec)) floader.copyFileInternaly(kept, instrumentDir(bank));
}

// Restarts the Pi into the kernel the instrument wants; waits for it.
void PiHost::kernelSwitch(const std::string &instr, const NebConfig &config) {
    if (!KernelSwitch().switchFor(instr, config)) return;
    nebio::led_animation("loading", "rainbow");
    sleep(60);
    NLOG(log_, ERROR, "No restart after 60 s: starting %s on this kernel", instr.c_str());
    nebio::led_animation_stop();
}

void PiHost::killBootLedProgram() {
    NLOG(log_, INFO, "Killing LED program");
    std::system("pkill -1 -f /home/alarm/QB_Nebulae_V2/Code/nebulae/bootleds.py");
    std::system("pkill -1 -x bootleds");
}

HandlerEnv PiHost::handlerEnv() {
    if (!writer_) writer_ = std::make_unique<WaveWriter>(stick_);
    HandlerEnv env;
    env.writer = writer_.get();
    return env;
}

void PiHost::writeSystemFile(const std::string &path, const std::string &text) {
    mountFs("rw");
    try {
        NebulaeHost::writeSystemFile(path, text);
    } catch (...) {
        mountFs("ro");
        throw;
    }
    mountFs("ro");
}

}  // namespace neb
