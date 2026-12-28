// The programs bank's engine: the .prog's run entry, a process per
// instrument, OSC on its port (default 3020), -z/-Z when the .prog has them.
#pragma once

#include "engines/engine.h"

namespace neb {

class ProgramEngine : public Engine {
public:
    using Engine::Engine;

    std::unique_ptr<EncoderControlHandler> MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                       const std::string &aInstr,
                                                       const std::string &aBank,
                                                       const std::string &aName,
                                                       const NebConfig &aConfig) override;
    void Start(EncoderControlHandler &aHandler, const std::string &aName, const std::string &aPath,
               const NebConfig &aConfig, const JackSettings &aJack, const OnIdle &aOnIdle) override;
    MixSlot Slot() const override { return MixSlot::kPrograms; }
};

}  // namespace neb
