// controlhandlerSC.py: the SuperCollider bank. The engine is sclang, which
// loads the patches (/sclang/loadScFile) and answers /neb/sc/up; /scsynth/ routes
// go straight onto scsynth's control buses.
#pragma once

#include <string>
#include <vector>

#include "controlhandlerEncoders.h"

namespace neb {

// A /proc/net/udp(6) table (or a file like it) lists port (":0BC2") as a
// local address.
bool udpTableHasPort(const std::string &table, const std::string &port);

class SCControlHandler : public EncoderControlHandler {
public:
    SCControlHandler(Csound *csound, const Value &numberFiles, const OrderedDict *configData,
                     std::string instr = "a_granularlooper", std::string bank = "instr",
                     HandlerEnv env = HandlerEnv());

    void closeSockets() override;
    // /scsynth/<name>: straight onto its control bus; anything else (also
    // /sclang/<name>) to sclang, a control without an osc: line onto its bus too.
    void sendPath(const std::string &path, double value) override;
    std::string enginePrefix() const override { return "/sclang"; }
    std::set<std::string> reservedPaths() const override { return SCLANG_RESERVED_PATHS; }
    std::string engineMode() const override { return "supercollider"; }
    std::string engineTarget() const override { return "sclang"; }
    void setConfig(const NebConfig &config, const std::string &pages_path) override;
    void openEngine() override;
    void closeEngine() override;
    void synthIsUpStatus();
    // A loadScFile sent before sclang listens is lost: the bank stays silent.
    bool waitForSclangPort(double timeout = 30.0);
    // A refused patch is not loaded: sclang frees the old one, so the bank
    // stays silent.
    void loadScSynth(const Value &patch);
    void closeScSynthProcess();

    std::vector<std::pair<std::string, int>> scsynth_buses;  // name -> control bus of its "/scsynth/<name>" lines
    // name -> bus of a control without an osc: line, also sent to sclang.
    std::map<std::string, int> default_buses;
    std::string sc_routes;                                   // for sclang, with /sclang/loadScFile
    // Where waitForSclangPort() looks for sclang's UDP port.
    std::vector<std::string> udpTables = {"/proc/net/udp", "/proc/net/udp6"};
};

}  // namespace neb
