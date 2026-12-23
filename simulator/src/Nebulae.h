// What nebulae.py does around a bank on controlhandlerEncoders: read the
// instrument's nebconfig block, start its engine, run the handler's
// updateAll() on a thread of its own: Csound, SuperCollider and Pd.
#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

#include "CsoundEngine.h"
#include "SimNebio.h"
#include "controlhandler.h"
#include "nebconfig.h"
#include "ui.h"

namespace sim {

struct Paths {
    juce::File instrument;  // .scd, .pd or .instr
    juce::File audio;       // the USB stick's audio files
    juce::File sclang;      // sclang.exe
    juce::File pd;          // pd.exe
    juce::File csound;      // the Csound library
    // Frames added to the instrument's Csound buffers (-b, -B) for a sound
    // card slower than the Pi's.
    int extraBuffer = 0;
};

class Nebulae : public juce::Thread {
public:
    using Log = std::function<void(const juce::String &)>;

    Nebulae(SimNebio &nebio, juce::File repoDir, juce::File dataDir, Log log);
    ~Nebulae() override;

    // From the message thread; the load runs on the Nebulae thread.
    void load(const Paths &paths);
    // The engine exits; the next load starts it again.
    void stop();
    juce::String status() const;

private:
    void run() override;
    void doLoad(const Paths &paths);
    void stopEngine();
    void stopAll();
    void quitSclang();
    bool startSclang(const Paths &paths);
    bool startPd(const Paths &paths, int port);
    bool startCsound(const Paths &paths, const std::string &name, const std::string &audioDir,
                     const neb::NebConfig &config, const neb::HandlerEnv &env);
    void pipeOutput(juce::ChildProcess &process, const juce::String &name);
    void setStatus(const juce::String &text);
    // nebulae.py loadUI(): one UserInterface, given each new handler.
    void loadUi(const std::string &bank, const std::string &name);
    void reloadFromUi();
    void setBankDirs(const Paths &paths, const std::string &bank);
    // calibration_collector.py: the CV inputs with nothing plugged in.
    void calibrate();

    SimNebio &nebio_;
    juce::File repoDir_, dataDir_;
    Log log_;
    // The handler keeps the block's configData it was made with.
    neb::OrderedDict configData_;
    std::unique_ptr<neb::ControlHandler> handler_;
    std::unique_ptr<neb::UserInterface> ui_;
    Paths lastPaths_;
    CsoundEngine csound_;
    std::string lastInstrument_;
    juce::ChildProcess sclang_, pd_;
    bool sclangRunning_ = false;

    mutable std::mutex mutex_;
    std::unique_ptr<Paths> pending_;
    bool stopPending_ = false;
    juce::String status_ = "No instrument";
};

}  // namespace sim
