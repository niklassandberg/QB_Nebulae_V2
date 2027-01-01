#include "host/pihost.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>

#include "config/configsettings.h"
#include "config/settings.h"
#include "controls/controlhandlerSC.h"
#include "engines/pdconvert.h"
#include "host/fileloader.h"
#include "host/kernelswitch.h"
#include "host/nebio.h"
#include "util/textfile.h"

extern char **environ;

namespace neb {

namespace fs = std::filesystem;

namespace {

// The stock rpi-proto driver plays only 48000 at the right speed; the
// patched one (Resources/kernel/0002-*) runs all four.
const char *gProtoVersionFile = "/sys/module/snd_soc_rpi_proto/version";
const std::vector<int> kProtoRates = {8000, 32000, 48000, 96000};
// jack@.service's EnvironmentFile: jackd's options in live mode.
const std::string kJackOptionsFile = "/home/alarm/QB_Nebulae_V2/Code/config/jack_options.env";

bool Running(const char *aPgrep) { return std::system(aPgrep) == 0; }

std::string Unit(const JackSettings &aS) {
    return "jack@" + std::to_string(std::get<0>(aS)) + "-" + std::to_string(std::get<1>(aS)) + "-" +
           std::to_string(std::get<2>(aS)) + ".service";
}

void SendUdp(int aPort, const std::string &aBytes) {
    int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) return;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(static_cast<uint16_t>(aPort));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::sendto(sock, aBytes.data(), aBytes.size(), 0, reinterpret_cast<sockaddr *>(&to), sizeof to);
    ::close(sock);
}

// An OSC message with one int, packed by hand.
void SendOscInt(int aPort, const std::string &aAddress, int aValue) {
    std::string msg = aAddress;
    msg.append(4 - msg.size() % 4, '\0');
    msg += std::string(",i\0\0", 4);
    uint32_t be = htonl(static_cast<uint32_t>(aValue));
    msg.append(reinterpret_cast<const char *>(&be), 4);
    SendUdp(aPort, msg);
}

// Opened beside every Pd instrument: "exit;" from Nebulae ends Pd as its
// menu does, which closes its JACK client first. A signal or "pd quit" ends
// the process in the middle of a JACK cycle, an xrun for every client.
const char *kPdControlPatch = "/tmp/neb_pd_control.pd";

// Pd's commands from Nebulae ("exit;"), and /neb/pd/ready to nebio at the first
// DSP tick: Pd runs its scheduler, so DSP, only after every patch on its
// command line is loaded.
bool WritePdControlPatch() {
    std::string text = "#N canvas 0 50 450 300 12;\n"
                       "#X obj 10 10 loadbang;\n"
                       "#X msg 10 40 listen " + std::to_string(kPdControlPort) + " 127.0.0.1;\n"
                       "#X obj 10 70 netreceive -u;\n"
                       "#X obj 10 100 s pd;\n"
                       "#X obj 200 10 bang~;\n"
                       "#X obj 200 40 spigot 1;\n"
                       "#X obj 200 70 t b b;\n"
                       "#X msg 300 100 0;\n"
                       "#X msg 200 100 1;\n"
                       "#X obj 200 130 oscformat neb pd ready;\n"
                       "#X obj 200 160 list prepend send;\n"
                       "#X obj 200 190 list trim;\n"
                       "#X obj 200 250 netsend -u -b;\n"
                       "#X msg 10 220 connect 127.0.0.1 " + std::to_string(kListenPort) + ";\n"
                       "#X connect 0 0 1 0;\n"
                       "#X connect 1 0 2 0;\n"
                       "#X connect 2 0 3 0;\n"
                       "#X connect 4 0 5 0;\n"
                       "#X connect 5 0 6 0;\n"
                       "#X connect 6 1 7 0;\n"
                       "#X connect 7 0 5 1;\n"
                       "#X connect 6 0 8 0;\n"
                       "#X connect 8 0 9 0;\n"
                       "#X connect 9 0 10 0;\n"
                       "#X connect 10 0 11 0;\n"
                       "#X connect 11 0 12 0;\n"
                       "#X connect 0 0 13 0;\n"
                       "#X connect 13 0 12 0;\n";
    std::string error;
    return textfile::WriteAtomic(kPdControlPatch, text, error);
}

}  // namespace

PiHost::PiHost() : mCsound([this](const std::string &aLine) { NLOG(mLog, INFO, "%s", aLine.c_str()); }) {
    mCsound.mOnPerformanceThread = [this] { SetRealtime(); };
    live::gKernelMissing = [](const std::string &aKernel) {
        bool rt = kernelswitch::RunningRt();
        return aKernel == "rt" ? !rt && kernelswitch::RtInstalled() : rt;
    };
}

// The Nebulae's card, its only one.
AudioDevice PiHost::Audio(AudioApi aApi) {
    if (aApi == AudioApi::Jack) return {"jack", "", "system:capture_", "system:playback_", 0};
    return {"alsa", "hw:0,0", "", "", 0};
}

bool PiHost::StartCsound(const std::vector<std::string> &aOptions, const std::string &aOrc,
                         const std::string &aSco) {
    mCsoundOnJack = std::find(aOptions.begin(), aOptions.end(), "-+rtaudio=jack") != aOptions.end();
    return mCsound.Load("libcsound64.so") && mCsound.Start(aOptions, aOrc, aSco);
}

namespace {

// jackd's -P minus 5: its clients' threads.
int JackClientPriority() {
    live::Settings live = TheConfigSettings().Live();
    return (live.on ? live.priority : live::Settings().priority) - 5;
}

}  // namespace

// Stock Pd computes in its main thread at -rt's priority 6, which it sets
// itself at its start: set once, now that it is up. The other engines set
// their own (computepriority.h).
void PiHost::EngineStarted(const std::string &aBank) {
    if (aBank == "puredata" && mEngine > 0) SetComputePriority(mEngine, mLog);
}

// At normal priority even SCHED_IDLE threads interrupt the performance
// thread: dropouts on a Pi 3 while recording.
void PiHost::SetRealtime() {
    int prio = static_cast<int>(TheConfigSettings().CsoundRtPriority());
    if (prio == 0) return;
    // Through JACK a compute thread as the other engines' (computepriority.h).
    if (mCsoundOnJack)
        prio = std::max(1, std::min({prio, kComputePriority, JackClientPriority() - 1}));
    sched_param param{};
    param.sched_priority = prio;
    int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &param);
    if (err == 0)
        NLOG(mLog, INFO, "Csound thread: real-time priority %d (SCHED_FIFO)", prio);
    else
        NLOG(mLog, ERROR, "Csound thread: no real-time priority: %s", std::strerror(err));
}

std::vector<std::string> PiHost::PdCommand(const std::string &aPatch,
                                          const std::vector<std::string> &aAudioFlags) {
    std::vector<std::string> cmd = {"pd"};
    cmd.insert(cmd.end(), aAudioFlags.begin(), aAudioFlags.end());
    cmd.insert(cmd.end(), {"-rt", "-nogui"});
    for (const char *lib : {"else", "cyclone"}) {
        std::string libDir = std::string("/usr/lib/pd/extra/") + lib;
        std::error_code ec;
        if (fs::is_directory(libDir, ec)) cmd.insert(cmd.end(), {"-path", libDir, "-lib", lib});
    }
    if (WritePdControlPatch())
        cmd.insert(cmd.end(), {"-open", kPdControlPatch});
    else
        NLOG(mLog, ERROR, "no %s: Pd stops with a signal (an xrun)", kPdControlPatch);
    cmd.push_back(pdconvert::ForNebulae(aPatch));
    return cmd;
}

bool PiHost::StartProcess(const std::vector<std::string> &aCommand) {
    std::vector<char *> argv;
    for (auto &word : aCommand) argv.push_back(const_cast<char *>(word.c_str()));
    argv.push_back(nullptr);
    pid_t pid;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) return false;
    mEngine = pid;
    return true;
}

bool PiHost::ProcessRunning() {
    if (mEngine < 0) return false;
    if (waitpid(mEngine, nullptr, WNOHANG) == 0) return true;
    mEngine = -1;
    return false;
}

void PiHost::StopPd() {
    if (!ProcessRunning()) return;
    SendUdp(kPdControlPort, "exit;\n");
    for (int i = 0; i < 20; ++i) {
        if (waitpid(mEngine, nullptr, WNOHANG) != 0) {
            mEngine = -1;
            return;
        }
        usleep(50000);
    }
    NLOG(mLog, WARNING, "Pd did not exit by itself, stopping it");
    StopProcess();
}

// terminate(), after 4 s kill().
void PiHost::StopProcess() {
    if (!ProcessRunning()) return;
    kill(mEngine, SIGTERM);
    for (int i = 0; i < 40; ++i) {
        if (waitpid(mEngine, nullptr, WNOHANG) != 0) {
            mEngine = -1;
            return;
        }
        usleep(100000);
    }
    NLOG(mLog, ERROR, "The engine did not stop in time, killing it");
    kill(mEngine, SIGKILL);
    waitpid(mEngine, nullptr, 0);
    mEngine = -1;
}

bool PiHost::UdpPortBusy(int aPort) {
    char local[16];
    std::snprintf(local, sizeof local, ":%04X", aPort);
    return UdpTableHasPort("/proc/net/udp", local) || UdpTableHasPort("/proc/net/udp6", local);
}

// A scsynth killed by jackd is never rebooted by sclang: the next SC
// instrument would stay silent.
void PiHost::QuitScsynth() {
    // The SC handler's close has usually asked sclang already. A second
    // /sclang/quit that sclang handles late quits the NEXT server, the one
    // booted for the new instrument: wait for the first before asking again.
    for (int i = 0; i < 20; ++i) {
        if (!Running("pgrep -x scsynth > /dev/null")) return;
        usleep(100000);
    }
    NLOG(mLog, INFO, "scsynth still runs on jackd: asking sclang to quit it");
    SendOscInt(kSclangPort, "/sclang/quit", 0);
    for (int i = 0; i < 50; ++i) {
        if (!Running("pgrep -x scsynth > /dev/null")) return;
        usleep(100000);
    }
    NLOG(mLog, WARNING, "scsynth did not quit within 5 s");
}

bool PiHost::SetScsynthBuffer(int aFrames) {
    // The old patch goes first: a heavy one still running with a smaller -Z
    // falls behind (late periods) until sclang's soft reset frees it.
    nebio::ReadyWatch(kScEngine);
    SendOscInt(kSclangPort, "/sclang/free", 0);
    for (int i = 0; i < 100 && !nebio::Idle(kScEngine); ++i) usleep(10000);
    // "/cmd" ",si" "nebOwnBuffer" <frames>, padded to 4 bytes each.
    auto pad = [](std::string aS) {
        aS.push_back('\0');
        aS.append((4 - aS.size() % 4) % 4, '\0');
        return aS;
    };
    std::string msg = pad("/cmd") + pad(",si") + pad("nebOwnBuffer");
    uint32_t be = htonl(static_cast<uint32_t>(aFrames));
    msg.append(reinterpret_cast<const char *>(&be), 4);
    int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) return false;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(static_cast<uint16_t>(kScsynthPort));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bool done = false;
    if (::sendto(sock, msg.data(), msg.size(), 0, reinterpret_cast<sockaddr *>(&to), sizeof to) > 0) {
        // scsynth answers the sender: /done nebOwnBuffer once the new -Z is in
        // use (at most ~2 s), /fail from an scsynth without the command.
        timeval tv{0, 100000};
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        char buf[512];
        for (int i = 0; i < 25 && !done; ++i) {
            ssize_t n = ::recv(sock, buf, sizeof buf, 0);
            if (n <= 0) continue;
            std::string reply(buf, static_cast<size_t>(n));
            if (reply.compare(0, 5, "/fail") == 0) break;
            done = reply.compare(0, 5, "/done") == 0 && reply.find("nebOwnBuffer") != std::string::npos;
        }
    }
    ::close(sock);
    NLOG(mLog, done ? INFO : WARNING, "scsynth's own buffer -Z %d while running: %s", aFrames,
         done ? "done" : "not done, restarting it");
    return done;
}

std::vector<int> PiHost::CardRates() {
    if (Strip(textfile::Read(gProtoVersionFile).value_or("")) == "nebulae-rates-1") return kProtoRates;
    return {kDefaultSampleRate};
}

std::optional<JackSettings> PiHost::RunningJack() {
    std::istringstream out(CommandOutput(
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
            auto v = ParseInt(field);
            if (!v) return std::nullopt;
            values.push_back(static_cast<int>(*v));
        }
        if (values.empty()) return std::nullopt;
        return JackSettings{values[0], values.size() > 1 ? values[1] : kDefaultNperiods,
                            values.size() > 2 ? values[2] : kDefaultSampleRate};
    }
    return std::nullopt;
}

void PiHost::SetJackOptions(const std::string &aEnv) {
    if (textfile::Read(kJackOptionsFile).value_or("") == aEnv) return;
    std::string error;
    if (aEnv.empty()) {
        MountFs("rw");
        std::remove(kJackOptionsFile.c_str());
        MountFs("ro");
    } else if (!WriteSystemFile(kJackOptionsFile, aEnv, error)) {
        NLOG(mLog, ERROR, "Could not write %s: %s", kJackOptionsFile.c_str(), error.c_str());
        return;
    }
    mJackOptionsChanged = true;
}

void PiHost::StartJack(const JackSettings &aSettings) {
    auto current = RunningJack();
    if (current == aSettings && !mJackOptionsChanged) return;
    mJackOptionsChanged = false;
    if (current || Running("pgrep jackd > /dev/null 2>&1")) {
        NLOG(mLog, INFO, "jackd %s -> %s%s: restarting jackd", current ? Unit(*current).c_str() : "running",
             Unit(aSettings).c_str(), current == aSettings ? " (other options)" : "");
        QuitScsynth();
        StopJack();
        WaitForJackToDie();
    }
    NLOG(mLog, DEBUG, "starting %s", Unit(aSettings).c_str());
    std::system(("systemctl start " + Unit(aSettings)).c_str());
}

// Until jackd takes clients, not only runs: a Pd started earlier gives up
// ("couldn't connect to server") and stays silent. jack_wait is in
// jack-example-tools.
void PiHost::WaitForJackToStart() {
    const int timeout = 10;
    double start = TheClock().Time();
    if (std::system(("jack_wait -w -t " + std::to_string(timeout) + " > /dev/null 2>&1").c_str()) == 0)
        NLOG(mLog, INFO, "jackd takes clients after %.2f s", TheClock().Time() - start);
    else
        NLOG(mLog, ERROR, "jackd does not take clients after %d s", timeout);
}

// The engines' mix leaves while jackd still answers.
void PiHost::StopJack() {
    mMix.Close();
    std::system("systemctl stop 'jack@*.service'");
}

void PiHost::WaitForJackToDie() {
    int count = 0;
    while (Running("pgrep jackd > /dev/null 2>&1")) {
        if (++count > 10) {
            StopJack();
            NLOG(mLog, ERROR, "jackd did not stop within 2 seconds");
            return;
        }
        usleep(200000);
        NLOG(mLog, DEBUG, "jackd has not died yet...");
    }
}

// JACK stops: the engine opens the card itself (run_as_jack off).
void PiHost::LeaveJack() {
    StopJack();
    WaitForJackToDie();
}

void PiHost::ReloadFiles() { FileLoader().Reload(); }

// The stick's copy of the instruments replaces the device's: the one just
// chosen stays even when the stick no longer has it.
void PiHost::ReloadKeeping(const std::string &aBank, const std::string &aName) {
    std::string path = InstrumentPath(aBank, aName);
    FileLoader floader;
    std::string kept = floader.CopyFileInternaly(path, "/tmp/");
    nebio::LedAnimationStop();
    floader.Reload();
    nebio::LedAnimation("loading", "rainbow");
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        MountFs("rw");
        floader.CopyFileInternaly(kept, InstrumentDir(aBank));
        MountFs("ro");
    }
}

// Restarts the Pi into the kernel the instrument wants; waits for it.
void PiHost::SwitchKernel(const std::string &aInstr, const NebConfig &aConfig) {
    if (!KernelSwitch().SwitchFor(aInstr, aConfig)) return;
    nebio::LedAnimation("loading", "rainbow");
    sleep(60);
    NLOG(mLog, ERROR, "No restart after 60 s: starting %s on this kernel", aInstr.c_str());
    nebio::LedAnimationStop();
}

void PiHost::KillBootLedProgram() {
    NLOG(mLog, INFO, "Killing LED program");
    std::system("pkill -1 -x bootleds");
}

HandlerEnv PiHost::MakeHandlerEnv() {
    if (!mWriter) mWriter = std::make_unique<WaveWriter>(mStick);
    HandlerEnv env;
    env.writer = mWriter.get();
    return env;
}

bool PiHost::WriteSystemFile(const std::string &aPath, const std::string &aText, std::string &aError) {
    MountFs("rw");
    bool ok = NebulaeHost::WriteSystemFile(aPath, aText, aError);
    MountFs("ro");
    return ok;
}

}  // namespace neb
