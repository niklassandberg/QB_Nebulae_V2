// The Csound bank: the shared encoder code (send:, page:, hold:) with
// Csound's channels as the engine. Every control also writes its own channel
// (pitch, speed, ...) as before: an instrument without a block is unchanged.
#pragma once

#include <set>
#include <string>
#include <unordered_map>

#include "controls/controlhandlerEncoders.h"

namespace neb {

class CsoundControlHandler : public EncoderControlHandler {
public:
    CsoundControlHandler(Csound *aCsound, int aNumberFiles, const ConfigBlock *aConfigData,
                         std::string aInstr = "a_granularlooper", std::string aBank = "instr",
                         HandlerEnv aEnv = HandlerEnv());

    ControlMode EngineMode() const override { return ControlMode::Normal; }
    std::string EngineTarget() const override { return "csound"; }
    // csound:<name> -> the channel <name>.
    std::optional<std::string> EnginePath(const std::string &aAddress) const override;
    // The channels Nebulae writes and reads itself.
    std::set<std::string> ReservedPaths() const override;
    bool DefaultSends() const override { return false; }
    // The buttons come from the block at the start (ControlHandler), as before.
    void SetConfig(const NebConfig &aConfig, const std::string &aPagesPath) override;
    void SendPath(const std::string &aPath, double aValue) override;
    void OpenEngine() override {}
    void CloseEngine() override {}
    void SaveInstrument() override;
    // The modes as ControlHandler's: Csound has no raw encoders, no OSC.
    void EnterNormalMode() override { ControlHandler::EnterNormalMode(); }
    void EnterSecondaryMode() override { ControlHandler::EnterSecondaryMode(); }
    void EnterInstrSelMode() override;
    void CloseSockets() override { SavePages(); }
    void StartRawEncoders() override {}
    // The first UpdateAll sends everything.
    void SendAll() override {}
    void AttachCsound(Csound *aCsound) override;
    void UpdateAll() override;

private:
    std::unordered_map<std::string, double *> mChannelPtrs;
    double mDummy = 0.0;  // a channel without Csound (the tests)
};

}  // namespace neb
