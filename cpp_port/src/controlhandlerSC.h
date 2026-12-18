// controlhandlerSC.py: the SuperCollider bank. A channel with osc: lines goes
// to their paths (/scsynth/<name> straight onto a control bus), any other to
// sclang as /neb/<name>; encoder pages go to their own paths.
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
    // sclang writes the patch's own values (<patch>.state) 1 s after a change:
    // /sclang/save writes them now.
    void saveInstrument() override;
    // A control with osc: lines goes there, scaled; one without as /neb/<name>.
    void sendControl(const std::string &name, const Value &value) override;
    void sendChannel(const std::string &name, const Value &value);
    // /scsynth/<name>: straight onto its control bus; anything else (also
    // /sclang/<name>) to sclang, never to one of Nebulae's own messages.
    void sendPath(const std::string &path, double value) override;
    std::vector<ControlChannel *> rawChannels() const;
    void setConfig(const NebConfig &config, const std::string &pages_path) override;
    bool isRaw(const std::string &name) override;
    void setRawActive(bool state);  // also routes the clicks of both encoders to sclang
    void startRawEncoders();
    void enterSuperColliderMode();
    void enterNormalMode() override { enterSuperColliderMode(); }
    void enterSecondaryMode() override;
    void enterInstrSelMode() override;
    void updateAll() override;
    void startScOscServer();
    void synthIsUpStatus();
    // A loadScFile sent before sclang listens is lost: the bank stays silent.
    bool waitForSclangPort(double timeout = 30.0);
    // A patch that routes to a reserved name is not loaded: sclang frees the
    // old one, so the bank stays silent.
    void loadScSynth(const Value &patch);
    void closeScSynthProcess();
    void sendScOscMessages();

    ScSend scSock;
    bool rawReady = false;
    std::vector<std::pair<std::string, int>> scsynth_buses;  // name -> control bus of its "/scsynth/<name>" lines
    std::string sc_routes;                                   // for sclang, with /sclang/loadScFile
    std::vector<std::string> refused;  // SCLANG_RESERVED names the patch routes to: not loaded
    // Where waitForSclangPort() looks for sclang's UDP port.
    std::vector<std::string> udpTables = {"/proc/net/udp", "/proc/net/udp6"};

private:
    std::vector<std::unique_ptr<ControlChannel>> rawOwned_;
};

}  // namespace neb
