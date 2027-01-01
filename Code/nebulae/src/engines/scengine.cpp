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

bool ScEngine::Start(EncoderControlHandler &aHandler, const std::string &, const std::string &aPath,
                     const NebConfig &, const JackSettings &, const AudioDevice &, const OnIdle &aOnIdle) {
    mHost.StartSclang();
    // sclang keeps the old patch until its soft reset: the handler calls
    // aOnIdle at /neb/sc/idle.
    auto &sc = static_cast<SCControlHandler &>(aHandler);
    sc.mOnIdle = aOnIdle;
    sc.LoadScSynth(aPath);
    sc.mOnIdle = nullptr;
    return true;
}

}  // namespace neb
