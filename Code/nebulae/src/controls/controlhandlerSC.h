// The SuperCollider bank. The engine is sclang, which
// loads the patches (/sclang/loadScFile) and answers /neb/sc/ready; scsynth:
// addresses go onto scsynth's control buses (ScEngine's targets).
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "controls/controlhandlerEncoders.h"

namespace neb {

// A /proc/net/udp(6) table (or a file like it) lists port (":0BC2") as a
// local address.
bool UdpTableHasPort(const std::string &aTable, const std::string &aPort);

class SCControlHandler : public EncoderControlHandler {
public:
    SCControlHandler(Csound *aCsound, int aNumberFiles, const ConfigBlock *aConfigData,
                     std::string aInstr = "a_granularlooper", std::string aBank = "instr",
                     HandlerEnv aEnv = HandlerEnv());

    void CloseSockets() override;
    ControlMode EngineMode() const override { return ControlMode::SuperCollider; }
    bool DefaultSends() const override { return false; }

    void SetConfig(const NebConfig &aConfig, const std::string &aPagesPath) override;
    // Until sclang's /neb/sc/ready: the patch is loaded, its controls can go.
    void SynthIsUpStatus();
    // Called once (Idle) during a load: at sclang's /neb/sc/idle (the old
    // patch gone, scsynth silent), else at its ready or a refused patch.
    std::function<void()> mOnIdle;
    void Idle();
    // A loadScFile sent before sclang listens is lost: the bank stays silent.
    bool WaitForSclangPort(double aTimeout = 30.0);
    // A refused patch is not loaded: sclang frees the old one, so the bank
    // stays silent.
    void LoadScSynth(const std::string &aPatch);
    void CloseScSynthProcess();
    // The running server's -z and -Z (sclang reads them from bootinstr.txt).
    EngineBuffer mServerOptions;

    std::string mScRoutes;                                   // for sclang, with /sclang/loadScFile
    // Where waitForSclangPort() looks for sclang's UDP port.
    std::vector<std::string> mUdpTables = {"/proc/net/udp", "/proc/net/udp6"};
};

}  // namespace neb
