// controlhandlerSC.py: the SuperCollider bank. The engine is sclang, which
// loads the patches (/sclang/loadScFile) and answers /neb/sc/up; /scsynth/ routes
// go straight onto scsynth's control buses.
#pragma once

#include <string>
#include <vector>

#include "controlhandlerEncoders.h"
#include "senders.h"

namespace neb {

class SCControlHandler : public EncoderControlHandler {
public:
    SCControlHandler(Csound *csound, const Value &numberFiles, const OrderedDict *configData,
                     std::string instr = "a_granularlooper", std::string bank = "instr",
                     HandlerEnv env = HandlerEnv());

    void closeSockets() override;
    // /scsynth/<name>: straight onto its control bus; anything else (also
    // /sclang/<name>) to sclang.
    void sendPath(const std::string &path, double value) override;
    std::string enginePrefix() const override { return "/sclang"; }
    std::set<std::string> reservedPaths() const override { return SCLANG_RESERVED_PATHS; }
    std::string engineMode() const override { return "supercollider"; }
    std::string engineTarget() const override { return "sclang"; }
    void setConfig(const NebConfig &config, const std::string &pages_path) override;
    void enterNormalMode() override;
    void startScOscServer();
    void synthIsUpStatus();
    // A loadScFile sent before sclang listens is lost: the bank stays silent.
    bool waitForSclangPort(double timeout = 30.0);
    // A refused patch is not loaded: sclang frees the old one, so the bank
    // stays silent.
    void loadScSynth(const Value &patch);
    void closeScSynthProcess();

    ScSend scSock;
    std::vector<std::pair<std::string, int>> scsynth_buses;  // name -> control bus of its "/scsynth/<name>" lines
    std::string sc_routes;                                   // for sclang, with /sclang/loadScFile
    // Where waitForSclangPort() looks for sclang's UDP port.
    std::vector<std::string> udpTables = {"/proc/net/udp", "/proc/net/udp6"};
};

}  // namespace neb
