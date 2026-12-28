#include "engines/pdengine.h"

#include "controls/controlhandlerPD.h"

namespace neb {

std::unique_ptr<EncoderControlHandler> PdEngine::MakeHandler(int aFiles, ConfigBlock *aBlock,
                                                             const std::string &aInstr,
                                                             const std::string &aBank,
                                                             const std::string &aName,
                                                             const NebConfig &aConfig) {
    return std::make_unique<PDControlHandler>(nullptr, aFiles, aBlock, aInstr, aBank,
                                              OscPort(aName, aConfig, kPdPort),
                                              mHost.MakeHandlerEnv());
}

void PdEngine::Start(EncoderControlHandler &aHandler, const std::string &aName,
                     const std::string &aPath, const NebConfig &aConfig,
                     const JackSettings &aJack, const OnIdle &aOnIdle) {
    // A new process: silent until it runs.
    if (aOnIdle) aOnIdle();
    if (!aHandler.mRefused.empty()) return;
    StartProcess(mHost.PdCommand(aPath, mOptions.PdAudioBuf(aName, aConfig, aJack)),
                 aHandler.mOscPort, aName);
}

}  // namespace neb
