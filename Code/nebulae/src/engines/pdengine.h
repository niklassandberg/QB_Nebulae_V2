// The Pure Data bank's engine: a Pd process per patch, on JACK, OSC on its
// port (default 3000).
#pragma once

#include "engines/engine.h"

namespace neb {

// Pd on aPort, as PdEngine::Targets gives it (also the tests).
std::vector<nebio::TargetSpec> PdTargets(int aPort);

class PdEngine : public Engine {
public:
    using Engine::Engine;

    std::unique_ptr<EncoderControlHandler> MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                       const std::string &aInstr,
                                                       const std::string &aBank,
                                                       const std::string &aName,
                                                       const NebConfig &aConfig) override;
    bool Start(EncoderControlHandler &aHandler, const std::string &aName, const std::string &aPath,
               const NebConfig &aConfig, const JackSettings &aJack, const AudioDevice &aAudio,
               const OnIdle &aOnIdle) override;
    std::vector<nebio::TargetSpec> Targets(const std::string &aName,
                                           const NebConfig &aConfig) const override;
    MixSlot Slot() const override { return MixSlot::kPd; }
    std::string Name() const override { return "pd"; }
    bool HasAlsa(const NebConfig &) const override { return true; }

protected:
    void StopEngine() override { mHost.StopPd(); }

private:
    std::vector<std::string> AudioFlags(const std::string &aName, const NebConfig &aConfig,
                                        const JackSettings &aJack, const AudioDevice &aAudio);
    // Pd's smallest buffer on the card measured: 64 x 2 at 48 kHz.
    static constexpr int kMinAlsaMs = 3;
    // A patch that never switches DSP on is not waited for longer.
    static constexpr double kReadyTimeout = 5.0;
};

}  // namespace neb
