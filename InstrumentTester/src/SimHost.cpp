#include "SimHost.h"

#include <juce_osc/juce_osc.h>

#include "Platform.h"
#include "controlhandlerSC.h"
#include "pdconvert.h"

namespace sim {

namespace {

// Lines from a child process to the log, on a thread of its own: reading
// blocks until the process writes.
class OutputReader : public juce::Thread {
public:
    OutputReader(juce::ChildProcess &process, juce::String name, SimHost::Log log)
        : juce::Thread("output " + name), process_(process), name_(std::move(name)), log_(std::move(log)) {}
    ~OutputReader() override { stopThread(2000); }

    void run() override {
        juce::String line;
        char c;
        while (!threadShouldExit() && process_.readProcessOutput(&c, 1) == 1) {
            if (c == '\n') {
                log_(name_ + ": " + line.trimEnd());
                line.clear();
            } else {
                line += c;
            }
        }
    }

private:
    juce::ChildProcess &process_;
    juce::String name_;
    SimHost::Log log_;
};

}  // namespace

juce::String forwardSlashes(const juce::File &f) { return f.getFullPathName().replaceCharacter('\\', '/'); }

SimHost::SimHost(juce::File repoDir, juce::File dataDir, Log log)
    : repoDir_(std::move(repoDir)), dataDir_(std::move(dataDir)), log_(std::move(log)),
      csound_([this](const std::string &line) { log_(juce::String(line)); }) {}

SimHost::~SimHost() {
    csound_.Stop();
    if (engine_.isRunning()) engine_.kill();
    stopSclang();
    readers_.clear();
}

std::vector<std::string> SimHost::CsoundAudioOptions() { return platform::CsoundAudioOptions(); }

bool SimHost::StartCsound(const std::vector<std::string> &options, const std::string &orc,
                          const std::string &sco) {
    if (!csound_.Load(paths_.csound.getFullPathName().toStdString())) {
        log_("No Csound library: " + paths_.csound.getFullPathName());
        return false;
    }
    if (paths_.extraBuffer > 0) {
        juce::String buffers;
        for (auto &o : options)
            if (o.rfind("-B", 0) == 0 || o.rfind("-b", 0) == 0) buffers << " " << o;
        log_("Csound buffers with " + juce::String(paths_.extraBuffer) + " extra frames:" + buffers);
    }
    return csound_.Start(options, orc, sco);
}

std::vector<std::string> SimHost::PdCommand(const std::string &patch) {
    return {paths_.pd.getFullPathName().toStdString(), "-nogui", "-noprefs", "-stderr",
            neb::pdconvert::ForNebulae(patch)};
}

bool SimHost::StartProcess(const std::vector<std::string> &command) {
    juce::StringArray cmd;
    for (auto &word : command) cmd.add(word);
    if (!engine_.start(cmd, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) return false;
    pipeOutput(engine_, juce::File(cmd[0]).getFileNameWithoutExtension());
    return true;
}

bool SimHost::UdpPortBusy(int port) { return platform::udpPortBusy(port); }

void SimHost::StartSclang() {
    // Also a sclang left from an earlier run: it has NebInterface on that port.
    if (platform::udpPortBusy(neb::kSclangPort)) return;
    // The repository's NebInterface and friends, as the Pi installs them. An
    // installed copy of one of them (in SuperCollider's user Extensions) would
    // be a duplicate class: the repository's wins.
    auto extensions = repoDir_.getChildFile("Resources/SuperCollider/Extensions");
    auto userExtensions = platform::scUserExtensions();
    juce::String exclude;
    for (auto &dir : extensions.findChildFiles(juce::File::findDirectories, false))
        if (userExtensions.getChildFile(dir.getFileName()).isDirectory())
            exclude += "    - " + forwardSlashes(userExtensions.getChildFile(dir.getFileName())) + "\n";
    auto conf = dataDir_.getChildFile("sclang_conf.yaml");
    conf.replaceWithText("includePaths:\n    - " + forwardSlashes(extensions) + "\nexcludePaths:" +
                         (exclude.isEmpty() ? " []\n" : "\n" + exclude) + "postInlineWarnings: false\n");
    auto startup = dataDir_.getChildFile("startup.scd");
    startup.replaceWithText("NebInterface.audioPath = \"" + forwardSlashes(paths_.audio) + "/\";\n"
                            "s = Server.default;\nNebInterface.init(s);\n");
    juce::StringArray cmd{paths_.sclang.getFullPathName(), "-l", conf.getFullPathName(), startup.getFullPathName()};
    log_("Starting sclang");
    platform::prepareSclang(paths_.sclang);
    if (!sclang_.start(cmd, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) {
        log_("Could not start " + paths_.sclang.getFullPathName());
        return;
    }
    pipeOutput(sclang_, "sclang");
    auto end = juce::Time::getMillisecondCounterHiRes() + 60000.0;
    while (juce::Time::getMillisecondCounterHiRes() < end && sclang_.isRunning()) {
        if (platform::udpPortBusy(neb::kSclangPort)) return;
        juce::Thread::sleep(50);
    }
    log_("sclang does not listen on " + juce::String(neb::kSclangPort));
}

// nebulae.py quit_scsynth(): sclang quits its scsynth.
void SimHost::QuitScsynth() {
    if (!platform::udpPortBusy(neb::kSclangPort)) return;
    juce::OSCSender sclang;
    if (sclang.connect("127.0.0.1", neb::kSclangPort))
        sclang.send(juce::OSCAddressPattern("/sclang/quit"), (juce::int32) 0);
}

void SimHost::stopSclang() {
    if (!sclang_.isRunning()) return;
    // scsynth outlives a killed sclang.
    juce::OSCSender scsynth;
    if (scsynth.connect("127.0.0.1", 57110)) scsynth.send(juce::OSCAddressPattern("/quit"));
    sclang_.kill();
}

// sclang's UDP port as /proc/net/udp shows it: startSclang() waited for it,
// so waitForSclangPort() finds it.
void SimHost::HandlerCreated(neb::ControlHandler &handler) {
    auto *sc = dynamic_cast<neb::SCControlHandler *>(&handler);
    if (!sc) return;
    auto table = dataDir_.getChildFile("udp");
    table.replaceWithText("  sl  local_address\n   0: 0100007F:0BC2\n");
    sc->udpTables = {table.getFullPathName().toStdString()};
}

std::string SimHost::BootInstrPath() { return dataDir_.getChildFile("bootinstr.txt").getFullPathName().toStdString(); }

std::string SimHost::FirmwareDir() { return forwardSlashes(repoDir_).toStdString() + "/"; }

// The audio files as conductor.py's file handler lists them: forward
// slashes, so a path in Csound's orchestra needs no escapes.
void SimHost::SetupConductor(neb::Conductor &conductor) {
    conductor.dir = forwardSlashes(paths_.audio).toStdString() + "/";
    conductor.logPath = dataDir_.getChildFile("formattedcsd.txt").getFullPathName().toStdString();
}

neb::HandlerEnv SimHost::MakeHandlerEnv() {
    neb::HandlerEnv env;
    env.settingsDir = dataDir_.getFullPathName().toStdString() + "/";
    return env;
}

void SimHost::pipeOutput(juce::ChildProcess &process, const juce::String &name) {
    readers_.push_back(std::make_unique<OutputReader>(process, name, log_));
    readers_.back()->startThread();
}

}  // namespace sim
