#include "NebulaeThread.h"

#include "calibration.h"
#include "configsettings.h"
#include "control.h"
#include "controlhandlerEncoders.h"
#include "nebconfig.h"
#include "nebmixer.h"
#include "ui.h"

namespace sim {

NebulaeThread::NebulaeThread(SimNebio &nebio, juce::File repoDir, juce::File dataDir, Log log)
    : juce::Thread("Nebulae"), nebio_(nebio), repoDir_(std::move(repoDir)), dataDir_(std::move(dataDir)),
      log_(std::move(log)), host_(repoDir_, dataDir_, log_) {
    dataDir_.createDirectory();
    auto defaults = dataDir_.getChildFile("defaultnebsettings.txt");
    if (!defaults.existsAsFile()) repoDir_.getChildFile("Code/config/defaultnebsettings.txt").copyFileTo(defaults);
    neb::SetNebioC(&nebio_);
    neb::nebmixer::SetAsound(nullptr);
    neb::config::gConfigFile = dataDir_.getChildFile("configsettings.txt").getFullPathName().toStdString();
    neb::gCalibrationPath = dataDir_.getChildFile("calibration_data.txt").getFullPathName().toStdString();
    if (!dataDir_.getChildFile("calibration_data.txt").existsAsFile()) calibrate();
    neb::ui::gPopen = [this](const std::vector<std::string> &command) {
        log_("Not in the instrument tester: " + juce::String(command.empty() ? "" : command.back()));
    };
    startThread();
}

NebulaeThread::~NebulaeThread() {
    stopThread(4000);
    nebulae_.reset();
}

void NebulaeThread::load(const Paths &paths) {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_ = std::make_unique<Paths>(paths);
    notify();
}

void NebulaeThread::stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_.reset();
    stopPending_ = true;
    notify();
}

juce::String NebulaeThread::status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void NebulaeThread::setStatus(const juce::String &text) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (status_ == text) return;
        status_ = text;
    }
    log_(text);
}

void NebulaeThread::run() {
    while (!threadShouldExit()) {
        std::unique_ptr<Paths> next;
        bool stop = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            next = std::move(pending_);
            std::swap(stop, stopPending_);
        }
        try {
            if (stop && nebulae_) {
                nebulae_->Stop();
                host_.stopSclang();
                setStatus("Stopped");
            }
            if (next) doLoad(*next);
            if (nebulae_ && nebulae_->Handler()) {
                if (!nebulae_->Step()) {
                    nebulae_->Stop();
                    setStatus("Csound ended");
                } else if (auto *enc = dynamic_cast<neb::EncoderControlHandler *>(nebulae_->Handler());
                           enc && !enc->refused.empty()) {
                    setStatus(juce::String(nebulae_->currentInstr) + " refused: routes to " +
                              juce::String(enc->refused.front()));
                } else {
                    setStatus("Playing " + juce::String(nebulae_->currentInstr));
                }
            }
        } catch (const std::exception &e) {
            setStatus(juce::String("Error: ") + e.what());
        }
        wait(2);
    }
}

void NebulaeThread::doLoad(const Paths &paths) {
    auto ext = paths.instrument.getFileExtension().toLowerCase();
    std::string bank = ext == ".scd" ? "supercollider" : ext == ".pd" ? "puredata" : ext == ".instr" ? "instr" : "";
    if (bank.empty()) {
        setStatus("Not an instrument: " + paths.instrument.getFileName());
        return;
    }
    setStatus("Loading " + paths.instrument.getFileName());
    setBankDirs(paths, bank);
    host_.setPaths(paths);
    if (!nebulae_) nebulae_ = std::make_unique<neb::Nebulae>(host_);
    nebulae_->Load(bank, paths.instrument.getFileNameWithoutExtension().toStdString());
}

void NebulaeThread::setBankDirs(const Paths &paths, const std::string &bank) {
    const std::pair<const char *, const char *> repoDirs[] = {
        {"instr", "Code/instr"}, {"supercollider", "Supercollider"}, {"puredata", "Code/pd"}};
    for (auto &[name, dirAndExt] : neb::gInstrDirs) {
        juce::File dir = paths.instrument.getParentDirectory();
        if (name != bank)
            for (auto &[b, rel] : repoDirs)
                if (name == b) dir = repoDir_.getChildFile(rel);
        dirAndExt.first = forwardSlashes(dir).toStdString() + "/";
    }
}

void NebulaeThread::calibrate() {
    neb::CalibrationCollector collector;
    collector.mountfs.clear();
    collector.env = host_.MakeHandlerEnv();
    collector.Collect(neb::gCalibrationPath);
    log_("Calibrated the CV inputs: " + juce::String(neb::gCalibrationPath));
}

}  // namespace sim
