// The programs bank's engine: the .prog's run entry, a process per
// instrument, OSC on its port (default 3020), -z/-Z when the .prog has them.
#pragma once

#include "engines/engine.h"

namespace neb {

// The program aName on aPort, as ProgramEngine::Targets gives it (also the
// tests).
std::vector<nebio::TargetSpec> ProgramTargets(const std::string &aName, int aPort);

class ProgramEngine : public Engine {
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
    MixSlot Slot() const override { return MixSlot::kPrograms; }
    // Only a program that says so (alsa,on: Programs/common/neb_audio.h).
    bool HasAlsa(const NebConfig &aConfig) const override;
    std::string Name() const override { return "prog"; }

private:
    // Our programs send it within a few JACK cycles of their start.
    static constexpr double kReadyTimeout = 2.0;
};

}  // namespace neb
