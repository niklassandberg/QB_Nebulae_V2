#include "SimHost.h"

#include <juce_osc/juce_osc.h>

#include "Platform.h"
#include "controls/controlhandlerSC.h"
#include "engines/pdconvert.h"

namespace sim {

namespace {

// Lines from a child process to the log, on a thread of its own: reading
// blocks until the process writes.
class OutputReader : public juce::Thread {
public:
    OutputReader(juce::ChildProcess &process, juce::String name, SimHost::Log log)
        : juce::Thread("output " + name), mProcess(process), mName(std::move(name)), mLog(std::move(log)) {}
    ~OutputReader() override { stopThread(2000); }

    void run() override {
        juce::String line;
        char c;
        while (!threadShouldExit() && mProcess.readProcessOutput(&c, 1) == 1) {
            if (c == '\n') {
                mLog(mName + ": " + line.trimEnd());
                line.clear();
            } else {
                line += c;
            }
        }
    }

private:
    juce::ChildProcess &mProcess;
    juce::String mName;
    SimHost::Log mLog;
};

}  // namespace

juce::String forwardSlashes(const juce::File &f) { return f.getFullPathName().replaceCharacter('\\', '/'); }

SimHost::SimHost(juce::File repoDir, juce::File dataDir, Log log)
    : mRepoDir(std::move(repoDir)), mDataDir(std::move(dataDir)), mLog(std::move(log)),
      mCsound([this](const std::string &line) { mLog(juce::String(line)); }) {}

SimHost::~SimHost() {
    mCsound.Stop();
    if (mEngine.isRunning()) mEngine.kill();
    stopSclang();
    mReaders.clear();
}

neb::AudioDevice SimHost::Audio(neb::AudioApi) {
    return {platform::AudioApi(), "", "", "", mPaths.extraBuffer};
}

bool SimHost::StartCsound(const std::vector<std::string> &options, const std::string &orc,
                          const std::string &sco) {
    if (!mCsound.Load(mPaths.csound.getFullPathName().toStdString())) {
        mLog("No Csound library: " + mPaths.csound.getFullPathName());
        return false;
    }
    if (mPaths.extraBuffer > 0) {
        juce::String buffers;
        for (auto &o : options)
            if (o.rfind("-B", 0) == 0 || o.rfind("-b", 0) == 0) buffers << " " << o;
        mLog("Csound buffers with " + juce::String(mPaths.extraBuffer) + " extra frames:" + buffers);
    }
    return mCsound.Start(options, orc, sco);
}

// Pd on the desktop's own audio, not JACK: the engine's audio flags do not apply.
std::vector<std::string> SimHost::PdCommand(const std::string &patch, const std::vector<std::string> &) {
    return {mPaths.pd.getFullPathName().toStdString(), "-nogui", "-noprefs", "-stderr",
            neb::pdconvert::ForNebulae(patch)};
}

bool SimHost::StartProcess(const std::vector<std::string> &command) {
    juce::StringArray cmd;
    for (auto &word : command) cmd.add(word);
    if (!mEngine.start(cmd, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) return false;
    pipeOutput(mEngine, juce::File(cmd[0]).getFileNameWithoutExtension());
    return true;
}

bool SimHost::UdpPortBusy(int port) { return platform::udpPortBusy(port); }

void SimHost::StartSclang() {
    // Also a sclang left from an earlier run: it has NebInterface on that port.
    if (platform::udpPortBusy(neb::kSclangPort)) return;
    // The repository's NebInterface and friends, as the Pi installs them. An
    // installed copy of one of them (in SuperCollider's user Extensions) would
    // be a duplicate class: the repository's wins.
    auto extensions = mRepoDir.getChildFile("Resources/SuperCollider/Extensions");
    auto userExtensions = platform::scUserExtensions();
    juce::String exclude;
    for (auto &dir : extensions.findChildFiles(juce::File::findDirectories, false))
        if (userExtensions.getChildFile(dir.getFileName()).isDirectory())
            exclude += "    - " + forwardSlashes(userExtensions.getChildFile(dir.getFileName())) + "\n";
    auto conf = mDataDir.getChildFile("sclang_conf.yaml");
    conf.replaceWithText("includePaths:\n    - " + forwardSlashes(extensions) + "\nexcludePaths:" +
                         (exclude.isEmpty() ? " []\n" : "\n" + exclude) + "postInlineWarnings: false\n");
    auto startup = mDataDir.getChildFile("startup.scd");
    startup.replaceWithText("NebInterface.audioPath = \"" + forwardSlashes(mPaths.audio) + "/\";\n"
                            "s = Server.default;\nNebInterface.init(s);\n");
    juce::StringArray cmd{mPaths.sclang.getFullPathName(), "-l", conf.getFullPathName(), startup.getFullPathName()};
    mLog("Starting sclang");
    platform::prepareSclang(mPaths.sclang);
    if (!mSclang.start(cmd, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) {
        mLog("Could not start " + mPaths.sclang.getFullPathName());
        return;
    }
    pipeOutput(mSclang, "sclang");
    auto end = juce::Time::getMillisecondCounterHiRes() + 60000.0;
    while (juce::Time::getMillisecondCounterHiRes() < end && mSclang.isRunning()) {
        if (platform::udpPortBusy(neb::kSclangPort)) return;
        juce::Thread::sleep(50);
    }
    mLog("sclang does not listen on " + juce::String(neb::kSclangPort));
}

// As on the Pi (PiHost::QuitScsynth): sclang quits its scsynth.
void SimHost::QuitScsynth() {
    if (!platform::udpPortBusy(neb::kSclangPort)) return;
    juce::OSCSender sclang;
    if (sclang.connect("127.0.0.1", neb::kSclangPort))
        sclang.send(juce::OSCAddressPattern("/sclang/quit"), (juce::int32) 0);
}

void SimHost::stopSclang() {
    if (!mSclang.isRunning()) return;
    // scsynth outlives a killed sclang.
    juce::OSCSender scsynth;
    if (scsynth.connect("127.0.0.1", 57110)) scsynth.send(juce::OSCAddressPattern("/quit"));
    mSclang.kill();
}

// sclang's UDP port as /proc/net/udp shows it: startSclang() waited for it,
// so waitForSclangPort() finds it.
void SimHost::HandlerCreated(neb::ControlHandler &handler) {
    auto *sc = dynamic_cast<neb::SCControlHandler *>(&handler);
    if (!sc) return;
    auto table = mDataDir.getChildFile("udp");
    table.replaceWithText("  sl  local_address\n   0: 0100007F:0BC2\n");
    sc->mUdpTables = {table.getFullPathName().toStdString()};
}

std::string SimHost::BootInstrPath() { return mDataDir.getChildFile("bootinstr.txt").getFullPathName().toStdString(); }

std::string SimHost::FirmwareDir() { return forwardSlashes(mRepoDir).toStdString() + "/"; }

// The audio files as the Pi's file handler lists them: forward
// slashes, so a path in Csound's orchestra needs no escapes.
void SimHost::SetupConductor(neb::Conductor &conductor) {
    conductor.mDir = forwardSlashes(mPaths.audio).toStdString() + "/";
    conductor.mLogPath = mDataDir.getChildFile("formattedcsd.txt").getFullPathName().toStdString();
}

neb::HandlerEnv SimHost::MakeHandlerEnv() {
    neb::HandlerEnv env;
    env.settingsDir = mDataDir.getFullPathName().toStdString() + "/";
    return env;
}

void SimHost::pipeOutput(juce::ChildProcess &process, const juce::String &name) {
    mReaders.push_back(std::make_unique<OutputReader>(process, name, mLog));
    mReaders.back()->startThread();
}

}  // namespace sim
