// The SuperCollider bank's engine: sclang (a service on the Pi) loads the
// patch; its scsynth stays from one patch to the next (Nebulae::StartEngine
// restarts it when JACK or -z/-Z change).
#pragma once

#include "engines/engine.h"

namespace neb {

// sclang and scsynth, as ScEngine::Targets gives them (also the tests).
std::vector<nebio::TargetSpec> ScTargets(const NebConfig &aConfig);

class ScEngine : public Engine {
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
    MixSlot Slot() const override { return MixSlot::kSc; }
    std::string Name() const override { return kScEngine; }
    // scsynth's ALSA driver (sc-alsa-driver.patch): sclang boots it with the
    // card from bootinstr.txt (NebInterface.setServerOptions).
    bool HasAlsa(const NebConfig &) const override { return true; }
};

}  // namespace neb
