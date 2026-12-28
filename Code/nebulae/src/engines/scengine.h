// The SuperCollider bank's engine: sclang (a service on the Pi) loads the
// patch; its scsynth stays from one patch to the next (Nebulae::StartEngine
// restarts it when JACK or -z/-Z change).
#pragma once

#include "engines/engine.h"

namespace neb {

class ScEngine : public Engine {
public:
    using Engine::Engine;

    std::unique_ptr<EncoderControlHandler> MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                       const std::string &aInstr,
                                                       const std::string &aBank,
                                                       const std::string &aName,
                                                       const NebConfig &aConfig) override;
    void Start(EncoderControlHandler &aHandler, const std::string &aName, const std::string &aPath,
               const NebConfig &aConfig, const JackSettings &aJack, const OnIdle &aOnIdle) override;
    MixSlot Slot() const override { return MixSlot::kSc; }
};

}  // namespace neb
