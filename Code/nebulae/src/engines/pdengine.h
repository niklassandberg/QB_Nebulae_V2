// The Pure Data bank's engine: a Pd process per patch, on JACK, OSC on its
// port (default 3000).
#pragma once

#include "engines/engine.h"

namespace neb {

class PdEngine : public Engine {
public:
    using Engine::Engine;

    std::unique_ptr<EncoderControlHandler> MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                       const std::string &aInstr,
                                                       const std::string &aBank,
                                                       const std::string &aName,
                                                       const NebConfig &aConfig) override;
    void Start(EncoderControlHandler &aHandler, const std::string &aName, const std::string &aPath,
               const NebConfig &aConfig, const JackSettings &aJack, const OnIdle &aOnIdle) override;
    MixSlot Slot() const override { return MixSlot::kPd; }
    void Stop() override { mHost.StopPd(); }
};

}  // namespace neb
