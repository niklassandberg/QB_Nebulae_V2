// The simulator's answers to what the main program (Code/nebulae nebulae.cpp)
// asks the machine: Csound from the chosen library, sclang and Pd from the
// chosen programs, the panel's folders; no JACK, stick or kernel switch.
#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <vector>

#include "engines/csoundlib.h"
#include "nebulae.h"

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

class SimHost : public neb::NebulaeHost {
public:
    using Log = std::function<void(const juce::String &)>;

    SimHost(juce::File repoDir, juce::File dataDir, Log log);
    ~SimHost() override;

    // The panel's fields, before each load.
    void setPaths(const Paths &paths) { mPaths = paths; }
    // Stop: sclang and its scsynth exit too.
    void stopSclang();

    // The desktop's own audio, whatever Nebulae asks for: no ALSA or JACK here.
    neb::AudioDevice Audio(neb::AudioApi) override;
    bool StartCsound(const std::vector<std::string> &options, const std::string &orc,
                     const std::string &sco) override;
    neb::Csound *GetCsound() override { return &mCsound; }
    bool CsoundPlaying() override { return mCsound.Performing(); }
    void StopCsound() override { mCsound.Stop(); }

    std::vector<std::string> PdCommand(const std::string &patch,
                                       const std::vector<std::string> &audioFlags) override;
    bool StartProcess(const std::vector<std::string> &command) override;
    bool ProcessRunning() override { return mEngine.isRunning(); }
    void StopProcess() override { mEngine.kill(); }
    bool UdpPortBusy(int port) override;

    void StartSclang() override;
    void QuitScsynth() override;
    void HandlerCreated(neb::ControlHandler &handler) override;

    std::string BootInstrPath() override;
    std::string FirmwareDir() override;
    void SetupConductor(neb::Conductor &conductor) override;
    neb::HandlerEnv MakeHandlerEnv() override;

private:
    void pipeOutput(juce::ChildProcess &process, const juce::String &name);

    juce::File mRepoDir, mDataDir;
    Log mLog;
    Paths mPaths;
    neb::CsoundLib mCsound;
    juce::ChildProcess mSclang, mEngine;
    std::vector<std::unique_ptr<juce::Thread>> mReaders;
};

// Forward slashes: what sclang and Csound's orchestra take on every system.
juce::String forwardSlashes(const juce::File &f);

}  // namespace sim
