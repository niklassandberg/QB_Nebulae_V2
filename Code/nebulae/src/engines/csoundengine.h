// The Csound bank's engine. Csound runs in Nebulae itself: on the card or
// through JACK (Nebulae chooses), each with the instrument's -b and -B. Live
// mode: one instance for every Csound instrument, soft reset between them.
#pragma once

#include <string>
#include <vector>

#include "engines/conductor.h"
#include "engines/engine.h"

namespace neb {

class CsoundEngine : public Engine {
public:
    CsoundEngine(NebulaeHost &aHost, Logger &aLog, const EngineOptions &aOptions,
                 Conductor &aConductor)
        : Engine(aHost, aLog, aOptions)
        , mConductor(aConductor) {}

    // The orchestra; its block (with the defaults) for the handler.
    bool Prepare(const std::string &aName, const NebConfig &aConfig, ConfigBlock &aBlock,
                 std::string &aError) override;
    bool HasAlsa(const NebConfig &) const override { return true; }
    std::unique_ptr<EncoderControlHandler> MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                       const std::string &aInstr,
                                                       const std::string &aBank,
                                                       const std::string &aName,
                                                       const NebConfig &aConfig) override;
    // Compiles into the idle instance (live mode) or starts a new one; the
    // handler's channels then point into it.
    bool Start(EncoderControlHandler &aHandler, const std::string &aName, const std::string &aPath,
               const NebConfig &aConfig, const JackSettings &aJack, const AudioDevice &aAudio,
               const OnIdle &aOnIdle) override;
    // The factory granular looper.
    std::string FallbackPath() const override;
    MixSlot Slot() const override { return MixSlot::kCsound; }
    bool Alive() override { return mHost.CsoundPlaying(); }
    // Csound ended by itself: Nebulae ends.
    bool Ended() override { return mRunning && !mHost.CsoundPlaying(); }
    std::string Name() const override { return "cs"; }

protected:
    bool Ready() override { return mHost.CsoundReady(); }
    // Live mode: the instance stays, silent and empty, for the next Csound
    // instrument (its audio files' tables too); else it goes.
    void ReleaseEngine() override;
    // The instance goes, an idle one too.
    void StopEngine() override;
    void ShutdownEngine() override {
        if (mRunning || mIdle) Stop();
    }

private:
    std::vector<std::string> AudioOptions(const AudioDevice &aAudio, const JackSettings &aJack,
                                          const ConfigBlock &aBlock);
    bool Shared() const;

    Conductor &mConductor;
    const ConfigBlock *mBlock = nullptr;
    bool mRunning = false;
    // The shared instance performs with no instrument (Release()).
    bool mIdle = false;
    // The instance's -b/-B, as it started with them.
    std::string mBuffers;
    bool mStartedOnce = false;
    // The running instrument, for the log.
    std::string mInstr;
};

}  // namespace neb
