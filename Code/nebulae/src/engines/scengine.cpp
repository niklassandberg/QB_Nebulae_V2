#include "engines/scengine.h"

#include "controls/controlhandlerSC.h"

namespace neb {

std::unique_ptr<EncoderControlHandler> ScEngine::MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                             const std::string &aInstr,
                                                             const std::string &aBank,
                                                             const std::string &,
                                                             const NebConfig &) {
    return std::make_unique<SCControlHandler>(nullptr, aFiles, aBlock, aInstr, aBank,
                                              mHost.MakeHandlerEnv());
}

// Two processes: sclang takes its controls and messages as paths and loads
// the patch, scsynth its controls as buses (NebCtl.kr reads them).
std::vector<nebio::TargetSpec> ScTargets(const NebConfig &aConfig) {
    std::vector<std::string> own = kNebMessages;
    own.insert(own.end(), kSclangReserved.begin(), kSclangReserved.end());
    nebio::TargetSpec sclang{"sclang", kSclangPort, nebio::TargetForm::kPath, "/sclang", "/sclang",
                             own, {}};
    nebio::TargetSpec scsynth{"scsynth", kScsynthPort, nebio::TargetForm::kBus, "", "", {},
                              aConfig.ScsynthBuses()};
    return {sclang, scsynth};
}

std::vector<nebio::TargetSpec> ScEngine::Targets(const std::string &,
                                                 const NebConfig &aConfig) const {
    return ScTargets(aConfig);
}

bool ScEngine::Start(EncoderControlHandler &aHandler, const std::string &aName,
                     const std::string &aPath,
                     const NebConfig &aConfig, const JackSettings &, const AudioDevice &,
                     const OnIdle &aOnIdle) {
    mHost.StartSclang();
    // Again for every patch: its buses are the patch's.
    AddTargets(aName, aConfig);
    // sclang keeps the old patch until its soft reset: the handler calls
    // aOnIdle at /neb/sc/idle.
    auto &sc = static_cast<SCControlHandler &>(aHandler);
    sc.mOnIdle = aOnIdle;
    sc.LoadScSynth(aPath);
    sc.mOnIdle = nullptr;
    return true;
}

}  // namespace neb
