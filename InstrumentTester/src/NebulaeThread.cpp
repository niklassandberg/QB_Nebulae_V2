#include "NebulaeThread.h"

#include "controls/calibration.h"
#include "config/configsettings.h"
#include "controls/control.h"
#include "controls/controlhandlerEncoders.h"
#include "config/nebconfig.h"
#include "host/nebmixer.h"
#include "ui/ui.h"

namespace sim {

NebulaeThread::NebulaeThread(SimNebio &nebio, juce::File repoDir, juce::File dataDir, Log log)
    : juce::Thread("Nebulae"), mNebio(nebio), mRepoDir(std::move(repoDir)), mDataDir(std::move(dataDir)),
      mLog(std::move(log)), mHost(mRepoDir, mDataDir, mLog) {
    mDataDir.createDirectory();
    auto defaults = mDataDir.getChildFile("defaultnebsettings.txt");
    if (!defaults.existsAsFile()) mRepoDir.getChildFile("Code/config/defaultnebsettings.txt").copyFileTo(defaults);
    neb::SetNebioC(&mNebio);
    neb::nebmixer::SetAsound(nullptr);
    neb::config::gConfigFile = mDataDir.getChildFile("configsettings.txt").getFullPathName().toStdString();
    neb::gCalibrationPath = mDataDir.getChildFile("calibration_data.txt").getFullPathName().toStdString();
    if (!mDataDir.getChildFile("calibration_data.txt").existsAsFile()) calibrate();
    neb::ui::gPopen = [this](const std::vector<std::string> &command) {
        mLog("Not in the instrument tester: " + juce::String(command.empty() ? "" : command.back()));
    };
    startThread();
}

NebulaeThread::~NebulaeThread() {
    stopThread(4000);
    mNebulae.reset();
}

void NebulaeThread::load(const Paths &paths) {
    std::lock_guard<std::mutex> lock(mMutex);
    mPending = std::make_unique<Paths>(paths);
    notify();
}

void NebulaeThread::stop() {
    std::lock_guard<std::mutex> lock(mMutex);
    mPending.reset();
    mStopPending = true;
    notify();
}

juce::String NebulaeThread::status() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mStatus;
}

void NebulaeThread::setStatus(const juce::String &text) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mStatus == text) return;
        mStatus = text;
    }
    mLog(text);
}

void NebulaeThread::run() {
    while (!threadShouldExit()) {
        std::unique_ptr<Paths> next;
        bool stop = false;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            next = std::move(mPending);
            std::swap(stop, mStopPending);
        }
        if (stop && mNebulae) {
            mNebulae->Stop();
            mHost.stopSclang();
            setStatus("Stopped");
        }
        if (next) doLoad(*next);
        if (mNebulae && mNebulae->Handler()) {
            if (!mNebulae->Step()) {
                mNebulae->Stop();
                setStatus("Csound ended");
            } else if (auto *enc = dynamic_cast<neb::EncoderControlHandler *>(mNebulae->Handler());
                       enc && !enc->mRefused.empty()) {
                setStatus(juce::String(mNebulae->mCurrentInstr) + " refused: routes to " +
                          juce::String(enc->mRefused.front()));
            } else {
                setStatus("Playing " + juce::String(mNebulae->mCurrentInstr));
            }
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
    mHost.setPaths(paths);
    if (!mNebulae) mNebulae = std::make_unique<neb::Nebulae>(mHost);
    mNebulae->Load(bank, paths.instrument.getFileNameWithoutExtension().toStdString());
}

void NebulaeThread::setBankDirs(const Paths &paths, const std::string &bank) {
    const std::pair<const char *, const char *> repoDirs[] = {
        {"instr", "Code/instr"}, {"supercollider", "Supercollider"}, {"puredata", "Code/pd"}};
    for (auto &[name, dirAndExt] : neb::gInstrDirs) {
        juce::File dir = paths.instrument.getParentDirectory();
        if (name != bank)
            for (auto &[b, rel] : repoDirs)
                if (name == b) dir = mRepoDir.getChildFile(rel);
        dirAndExt.first = forwardSlashes(dir).toStdString() + "/";
    }
}

void NebulaeThread::calibrate() {
    neb::CalibrationCollector collector;
    collector.mMountfs.clear();
    collector.mEnv = mHost.MakeHandlerEnv();
    collector.Collect(neb::gCalibrationPath);
    mLog("Calibrated the CV inputs: " + juce::String(neb::gCalibrationPath));
}

}  // namespace sim
