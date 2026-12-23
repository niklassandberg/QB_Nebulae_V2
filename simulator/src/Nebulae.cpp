#include "Nebulae.h"

#include "Platform.h"

#include <juce_core/juce_core.h>

#include <map>

#include "conductor.h"
#include "configsettings.h"
#include "control.h"
#include "controlhandlerPD.h"
#include "controlhandlerProg.h"
#include "controlhandlerSC.h"
#include "filehandler.h"
#include "nebconfig.h"
#include "nebio.h"
#include "nebmixer.h"

namespace sim {

namespace {

bool waitForPort(int port, double seconds, juce::ChildProcess &process) {
    auto end = juce::Time::getMillisecondCounterHiRes() + seconds * 1000.0;
    while (juce::Time::getMillisecondCounterHiRes() < end) {
        if (platform::udpPortBusy(port)) return true;
        if (!process.isRunning()) return false;
        juce::Thread::sleep(50);
    }
    return false;
}

juce::String forSc(const juce::File &f) { return f.getFullPathName().replaceCharacter('\\', '/'); }

// Lines from a child process to the log, on a thread of its own: reading
// blocks until the process writes.
class OutputReader : public juce::Thread {
public:
    OutputReader(juce::ChildProcess &process, juce::String name, Nebulae::Log log)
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
    Nebulae::Log log_;
};

std::vector<std::unique_ptr<OutputReader>> readers;

}  // namespace

Nebulae::Nebulae(SimNebio &nebio, juce::File repoDir, juce::File dataDir, Log log)
    : juce::Thread("Nebulae"), nebio_(nebio), repoDir_(std::move(repoDir)), dataDir_(std::move(dataDir)),
      log_(std::move(log)), csound_(log_) {
    dataDir_.createDirectory();
    auto defaults = dataDir_.getChildFile("defaultnebsettings.txt");
    if (!defaults.existsAsFile()) repoDir_.getChildFile("Code/config/defaultnebsettings.txt").copyFileTo(defaults);
    neb::setNebioC(&nebio_);
    neb::nebmixer::setAsound(nullptr);
    neb::config::CONFIG_FILE = dataDir_.getChildFile("configsettings.txt").getFullPathName().toStdString();
    neb::calibrationPath = dataDir_.getChildFile("calibration_data.txt").getFullPathName().toStdString();
    if (!dataDir_.getChildFile("calibration_data.txt").existsAsFile()) calibrate();
    neb::ui::popen = [this](const std::vector<std::string> &command) {
        log_("Not on the simulator: " + juce::String(command.empty() ? "" : command.back()));
    };
    startThread();
}

Nebulae::~Nebulae() {
    stopThread(4000);
    stopEngine();
    ui_.reset();
    handler_.reset();
    quitSclang();
    readers.clear();
}

void Nebulae::quitSclang() {
    if (!sclang_.isRunning()) return;
    // scsynth outlives a killed sclang.
    juce::OSCSender scsynth;
    if (scsynth.connect("127.0.0.1", 57110)) scsynth.send(juce::OSCAddressPattern("/quit"));
    sclang_.kill();
}

void Nebulae::stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_.reset();
    stopPending_ = true;
    notify();
}

void Nebulae::stopAll() {
    stopEngine();
    if (ui_) ui_->controlhandler = nullptr;
    handler_.reset();
    quitSclang();
    setStatus("Stopped");
}

void Nebulae::load(const Paths &paths) {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_ = std::make_unique<Paths>(paths);
    notify();
}

juce::String Nebulae::status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void Nebulae::setStatus(const juce::String &text) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_ = text;
    }
    log_(text);
}

void Nebulae::run() {
    while (!threadShouldExit()) {
        std::unique_ptr<Paths> next;
        bool stop = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            next = std::move(pending_);
            std::swap(stop, stopPending_);
        }
        try {
            if (stop) stopAll();
            if (next) doLoad(*next);
            if (handler_) {
                handler_->updateAll();
                if (ui_ && ui_->controlhandler == handler_.get()) {
                    ui_->update();
                    if (ui_->getReloadRequest()) reloadFromUi();
                }
            }
        } catch (const std::exception &e) {
            setStatus(juce::String("Error: ") + e.what());
            handler_.reset();
        }
        wait(2);
    }
}

void Nebulae::stopEngine() {
    if (handler_) handler_->closeSockets();
    if (pd_.isRunning()) pd_.kill();
    csound_.stop();
}

void Nebulae::doLoad(const Paths &paths) {
    auto ext = paths.instrument.getFileExtension().toLowerCase();
    auto name = paths.instrument.getFileNameWithoutExtension().toStdString();
    setStatus("Loading " + paths.instrument.getFileName());
    stopEngine();
    handler_.reset();

    auto config = neb::NebConfig::readFile(paths.instrument.getFullPathName().toStdString());
    configData_ = config.asDict();
    auto *dict = &configData_;
    neb::HandlerEnv env;
    env.settingsDir = dataDir_.getFullPathName().toStdString() + "/";
    // The audio files as conductor.py's file handler lists them: forward
    // slashes, so a path in Csound's orchestra needs no escapes.
    auto audioDir = forSc(paths.audio).toStdString() + "/";
    auto files = neb::I(neb::FileHandler(audioDir, {".wav", ".aif", ".aiff", ".flac"}).numFiles());
    auto pagesPath = paths.instrument.withFileExtension(".pages").getFullPathName().toStdString();

    if (ext == ".scd") {
        if (!startSclang(paths)) return;
        auto handler = std::make_unique<neb::SCControlHandler>(nullptr, files, dict, name, "supercollider", env);
        // sclang's UDP port as /proc/net/udp shows it: waitForSclangPort() finds it.
        auto table = dataDir_.getChildFile("udp");
        table.replaceWithText("  sl  local_address\n   0: 0100007F:0BC2\n");
        handler->udpTables = {table.getFullPathName().toStdString()};
        handler->setConfig(config, pagesPath);
        handler->enterNormalMode();
        handler->loadScSynth(neb::Value::str(forSc(paths.instrument).toStdString()));
        handler->startRawEncoders();
        handler->sendAll();
        handler_ = std::move(handler);
    } else if (ext == ".pd") {
        int port = neb::PD_PORT;
        try {
            port = config.oscPort(neb::PD_PORT);
        } catch (const std::exception &) {
        }
        auto handler = std::make_unique<neb::PDControlHandler>(nullptr, files, dict, name, "puredata", port, env);
        handler->setConfig(config, pagesPath);
        handler->enterNormalMode();
        if (handler->refused.empty() && !startPd(paths, port)) return;
        handler->startRawEncoders();
        handler->sendAll();
        handler_ = std::move(handler);
    } else if (ext == ".instr") {
        if (!startCsound(paths, name, audioDir, config, env)) return;
    } else {
        setStatus("Not an instrument: " + paths.instrument.getFileName());
        return;
    }
    auto *enc = dynamic_cast<neb::EncoderControlHandler *>(handler_.get());
    if (enc && !enc->refused.empty())
        setStatus(paths.instrument.getFileName() + " refused: routes to " + juce::String(enc->refused.front()));
    else
        setStatus("Playing " + paths.instrument.getFileName());
    const std::string bank = ext == ".scd" ? "supercollider" : ext == ".pd" ? "puredata" : "instr";
    lastPaths_ = paths;
    setBankDirs(paths, bank);
    loadUi(bank, name);
}

// The instr selector lists the loaded instrument's folder for its bank and
// the repository's folders for the others.
void Nebulae::setBankDirs(const Paths &paths, const std::string &bank) {
    const std::pair<const char *, const char *> repoDirs[] = {
        {"instr", "Code/instr"}, {"supercollider", "Supercollider"}, {"puredata", "Code/pd"}};
    for (auto &[name, dirAndExt] : neb::INSTR_DIRS) {
        juce::File dir = paths.instrument.getParentDirectory();
        if (name != bank)
            for (auto &[b, rel] : repoDirs)
                if (name == b) dir = repoDir_.getChildFile(rel);
        dirAndExt.first = forSc(dir).toStdString() + "/";
    }
}

void Nebulae::loadUi(const std::string &bank, const std::string &name) {
    if (!ui_) {
        ui_ = std::make_unique<neb::UserInterface>(handler_.get());
    } else {
        ui_->controlhandler = handler_.get();
        ui_->clearAllLEDs();
    }
    handler_->setInstrSelBank(bank);
    ui_->setCurrentInstr(name);
}

// nebulae.py run_engine(): the instr selector chose another instrument.
void Nebulae::reloadFromUi() {
    std::string instr = ui_->getNewInstr();
    std::string bank = handler_->getInstrSelBank();
    ui_->reload_flag = false;
    Paths next = lastPaths_;
    next.instrument = juce::File(neb::instrumentPath(bank, instr));
    log_("Reloading " + juce::String(instr) + " from " + juce::String(bank));
    doLoad(next);
}

// nebulae.py start(): the orchestra from the .instr and the audio files,
// Csound's options as on the Pi but its default audio device here.
bool Nebulae::startCsound(const Paths &paths, const std::string &name, const std::string &audioDir,
                          const neb::NebConfig &config, const neb::HandlerEnv &env) {
    if (!csound_.load(paths.csound)) {
        setStatus("No Csound library: " + paths.csound.getFullPathName());
        return false;
    }
    neb::Conductor conductor;
    conductor.dir = audioDir;
    conductor.logPath = dataDir_.getChildFile("formattedcsd.txt").getFullPathName().toStdString();
    conductor.generate_orc(name, "instr", config);
    std::vector<std::string> options{"-iadc", "-odac"};
    auto *bigBuffer = config.entry("-B");
    auto *buffer = config.entry("-b");
    int big = bigBuffer && !bigBuffer->empty() ? juce::String((*bigBuffer)[0]).getIntValue() : 512;
    int small = buffer && !buffer->empty() ? juce::String((*buffer)[0]).getIntValue() : 0;
#if JUCE_WINDOWS
    // PortAudio loads every ASIO driver; one of them (MOTU here) stopped mouse
    // and keyboard input to the panel. MME and no MIDI load none.
    for (const char *o : {"-+rtaudio=winmm", "-+rtmidi=null"}) options.push_back(o);
#endif
    big += paths.extraBuffer;
    if (small > 0) small += paths.extraBuffer;
    options.push_back("-B" + std::to_string(big));
    if (small > 0) options.push_back("-b" + std::to_string(small));
    if (paths.extraBuffer > 0)
        log_("Csound buffers with " + juce::String(paths.extraBuffer) + " extra frames: -B" + juce::String(big) +
             (small > 0 ? " -b" + juce::String(small) : juce::String()));
    for (const char *o : {"--realtime", "-m0", "-d"}) options.push_back(o);
    if (!csound_.start(options, conductor.curOrc, conductor.curSco)) {
        setStatus("Csound did not start " + paths.instrument.getFileName());
        return false;
    }
    configData_ = conductor.getConfigDict();
    handler_ = std::make_unique<neb::ControlHandler>(&csound_, neb::I(conductor.numFiles()), &configData_, name,
                                                     "instr", env);
    handler_->updateAll();
    if (lastInstrument_ != name) handler_->restoreAltToDefault();
    lastInstrument_ = name;
    return true;
}

bool Nebulae::startSclang(const Paths &paths) {
    // Also a sclang left from an earlier run: it has NebInterface on that port.
    if (platform::udpPortBusy(neb::SCLANG_PORT)) return true;
    // The repository's NebInterface and friends, as the Pi installs them.
    auto repo = repoDir_;
    // An installed copy of one of them (in SuperCollider's user Extensions)
    // would be a duplicate class: the repository's wins.
    auto extensions = repo.getChildFile("Resources/SuperCollider/Extensions");
    auto userExtensions = platform::scUserExtensions();
    juce::String exclude;
    for (auto &dir : extensions.findChildFiles(juce::File::findDirectories, false))
        if (userExtensions.getChildFile(dir.getFileName()).isDirectory())
            exclude += "    - " + forSc(userExtensions.getChildFile(dir.getFileName())) + "\n";
    auto conf = dataDir_.getChildFile("sclang_conf.yaml");
    conf.replaceWithText("includePaths:\n    - " + forSc(extensions) + "\nexcludePaths:" +
                         (exclude.isEmpty() ? " []\n" : "\n" + exclude) + "postInlineWarnings: false\n");
    auto startup = dataDir_.getChildFile("startup.scd");
    startup.replaceWithText("NebInterface.audioPath = \"" + forSc(paths.audio) + "/\";\n"
                            "s = Server.default;\nNebInterface.init(s);\n");
    juce::StringArray cmd{paths.sclang.getFullPathName(), "-l", conf.getFullPathName(), startup.getFullPathName()};
    setStatus("Starting sclang");
    platform::prepareSclang(paths.sclang);
    if (!sclang_.start(cmd, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) {
        setStatus("Could not start " + paths.sclang.getFullPathName());
        return false;
    }
    pipeOutput(sclang_, "sclang");
    if (!waitForPort(neb::SCLANG_PORT, 60.0, sclang_)) {
        setStatus("sclang does not listen on " + juce::String(neb::SCLANG_PORT));
        return false;
    }
    return true;
}

bool Nebulae::startPd(const Paths &paths, int port) {
    juce::StringArray cmd{paths.pd.getFullPathName(), "-nogui", "-noprefs", "-stderr", paths.instrument.getFullPathName()};
    setStatus("Starting Pd");
    if (!pd_.start(cmd, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) {
        setStatus("Could not start " + paths.pd.getFullPathName());
        return false;
    }
    pipeOutput(pd_, "pd");
    if (!waitForPort(port, 10.0, pd_)) log_("Pd does not listen on " + juce::String(port));
    return true;
}

void Nebulae::pipeOutput(juce::ChildProcess &process, const juce::String &name) {
    readers.push_back(std::make_unique<OutputReader>(process, name, log_));
    readers.back()->startThread();
}

}  // namespace sim

namespace sim {

void Nebulae::calibrate() {
    neb::HandlerEnv env;
    env.settingsDir = dataDir_.getFullPathName().toStdString() + "/";
    neb::ControlHandler ch(nullptr, neb::I(0), nullptr, "a_granularlooper", "instr", env);
    ch.updateAll();
    const char *const kNames[] = {"start", "size", "density", "overlap", "blend", "window", "speed", "pitch"};
    const int kSamples = 4096;
    std::map<std::string, double> avgs;
    for (int i = 0; i < kSamples; ++i) {
        ch.updateAll();
        for (auto *name : kNames) avgs[name] += ch.channeldict.at(name)->getRawCVValue().number();
    }
    juce::String text;
    for (auto *name : kNames)
        text << name << "," << juce::String(avgs[name] / kSamples, 17) << ",\n";
    dataDir_.getChildFile("calibration_data.txt").replaceWithText(text);
    log_("Calibrated the CV inputs: " + dataDir_.getChildFile("calibration_data.txt").getFullPathName());
}

}  // namespace sim
