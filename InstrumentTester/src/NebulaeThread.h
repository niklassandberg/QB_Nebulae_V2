// The main program (Code/nebulae nebulae.cpp) on a thread of its own, as the Pi
// runs it, with the instrument tester as its host; Load and Stop come from the panel.
#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <mutex>

#include "SimHost.h"
#include "SimNebio.h"

namespace sim {

class NebulaeThread : public juce::Thread {
public:
    using Log = SimHost::Log;

    NebulaeThread(SimNebio &nebio, juce::File repoDir, juce::File dataDir, Log log);
    ~NebulaeThread() override;

    // From the message thread; the load runs on the Nebulae thread.
    void load(const Paths &paths);
    // The engine exits; the next load starts it again.
    void stop();
    juce::String status() const;

private:
    void run() override;
    void doLoad(const Paths &paths);
    void setStatus(const juce::String &text);
    // The instr selector lists the loaded instrument's folder for its bank
    // and the repository's folders for the others.
    void setBankDirs(const Paths &paths, const std::string &bank);
    // The CV inputs averaged with nothing plugged in, as check_calibration does.
    void calibrate();

    SimNebio &mNebio;
    juce::File mRepoDir, mDataDir;
    Log mLog;
    SimHost mHost;
    std::unique_ptr<neb::Nebulae> mNebulae;

    mutable std::mutex mMutex;
    std::unique_ptr<Paths> mPending;
    bool mStopPending = false;
    juce::String mStatus = "No instrument";
};

}  // namespace sim
