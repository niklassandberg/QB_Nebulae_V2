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
    // calibration_collector.py: the CV inputs with nothing plugged in.
    void calibrate();

    SimNebio &nebio_;
    juce::File repoDir_, dataDir_;
    Log log_;
    SimHost host_;
    std::unique_ptr<neb::Nebulae> nebulae_;

    mutable std::mutex mutex_;
    std::unique_ptr<Paths> pending_;
    bool stopPending_ = false;
    juce::String status_ = "No instrument";
};

}  // namespace sim
