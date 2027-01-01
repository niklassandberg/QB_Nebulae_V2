#include "controls/controlhandlerCsound.h"

#include "host/nebio.h"

namespace neb {

CsoundControlHandler::CsoundControlHandler(Csound *aCsound, int aNumberFiles,
                                           const ConfigBlock *aConfigData, std::string aInstr,
                                           std::string aBank, HandlerEnv aEnv)
    : EncoderControlHandler(aCsound, aNumberFiles, aConfigData, std::move(aInstr), std::move(aBank),
                            0, std::move(aEnv)) {
    // Csound reads no encoder steps itself.
    for (auto &name : kEncoders) mEncoders[name].erase("rawencoder");
}

std::optional<std::string> CsoundControlHandler::EnginePath(const std::string &aAddress) const {
    std::string target, name;
    if (!SplitAddress(aAddress, target, name) || target != EngineTarget()) return std::nullopt;
    return name;
}

std::set<std::string> CsoundControlHandler::ReservedPaths() const {
    std::set<std::string> names = {"source_state", "eol", "sizestatus", "recordstatus",
                                   "bufferlength", "neb_ready"};
    for (auto *chn : mChannels) names.insert(chn->mName);
    for (auto *chn : mAltchannels) names.insert(chn->mName);
    return names;
}

void CsoundControlHandler::SetConfig(const NebConfig &aConfig, const std::string &aPagesPath) {
    mChannelPtrs.clear();
    SetRoutes(aConfig, aPagesPath);
}

void CsoundControlHandler::AttachCsound(Csound *aCsound) {
    mChannelPtrs.clear();
    ControlHandler::AttachCsound(aCsound);
}

void CsoundControlHandler::SendPath(const std::string &aPath, double aValue) {
    auto it = mChannelPtrs.find(aPath);
    if (it == mChannelPtrs.end()) {
        double *ptr = mCsound
                          ? mCsound->ChannelPtr(aPath, kCsoundControlChannel | kCsoundInputChannel)
                          : nullptr;
        it = mChannelPtrs.emplace(aPath, ptr ? ptr : &mDummy).first;
    }
    it->second[0] = aValue;
}

void CsoundControlHandler::SaveInstrument() {
    ControlHandler::SaveInstrument();
    SavePages();
}

void CsoundControlHandler::EnterInstrSelMode() {
    // The refused lines' red pulse hides the selector.
    if (!mRefused.empty()) nebio::LedAnimationStop();
    ControlHandler::EnterInstrSelMode();
}

void CsoundControlHandler::UpdateAll() {
    // file + reset chooses the CV targets of an instrument with pages.
    mFileResetCvAssign = !mPages.empty();
    ControlHandler::UpdateAll();
    // An instrument without send:, page: or hold: lines: nothing more per pass.
    if (mBindings.empty() && AllPages().empty()) return;
    if (mControlMode == ControlMode::Secondary) {
        SendControls(mAltchannels);
    } else if (mControlMode == ControlMode::Normal) {
        UpdateCvAssign();
        UpdateHoldLayer();
        SendControls(mChannels);
    }
}

}  // namespace neb
