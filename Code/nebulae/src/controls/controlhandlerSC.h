// The SuperCollider bank. The engine is sclang, which
// loads the patches (/sclang/loadScFile) and answers /neb/sc/ready; /scsynth/
// routes go straight onto scsynth's control buses.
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
    // /scsynth/<name>: straight onto its control bus; anything else (also
    // /sclang/<name>) to sclang, a control without an osc: line onto its bus too.
    void SendPath(const std::string &aPath, double aValue) override;
    std::string EnginePrefix() const override { return "/sclang"; }
    std::set<std::string> ReservedPaths() const override { return kSclangReservedPaths; }
    ControlMode EngineMode() const override { return ControlMode::SuperCollider; }
    std::string EngineTarget() const override { return "sclang"; }
    void SetConfig(const NebConfig &aConfig, const std::string &aPagesPath) override;
    void OpenEngine() override;
    void CloseEngine() override;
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

    std::vector<std::pair<std::string, int>> mScsynthBuses;  // name -> control bus of its "/scsynth/<name>" lines
    // name -> bus of a control without an osc: line, also sent to sclang.
    std::map<std::string, int, std::less<>> mDefaultBuses;
    std::string mScRoutes;                                   // for sclang, with /sclang/loadScFile
    // Where waitForSclangPort() looks for sclang's UDP port.
    std::vector<std::string> mUdpTables = {"/proc/net/udp", "/proc/net/udp6"};
};

}  // namespace neb
