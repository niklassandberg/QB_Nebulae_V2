// controlhandlerProg.py: the programs bank. Controls go to the program as
// OSC, by the .prog's osc: lines; encoder pages go to their own paths.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "controlhandlerEncoders.h"

namespace neb {

class ProgControlHandler : public EncoderControlHandler {
public:
    ProgControlHandler(Csound *csound, const Value &numberFiles, const OrderedDict *configData, std::string instr,
                       std::string bank, int oscPort, const std::vector<OscBinding> &bindings,
                       HandlerEnv env = HandlerEnv());

    void setConfig(const NebConfig &config, const std::string &pages_path) override;
    void closeSockets() override;
    // Nebulae saves what it sends; /neb/save is for a program's own values.
    void saveInstrument() override;
    void sendControl(const std::string &name, const Value &value) override;
    void sendPath(const std::string &path, double value) override;
    void enterProgramsMode();
    void enterNormalMode() override { enterProgramsMode(); }
    // nebulae.py starts the handler once the program listens: everything goes
    // on the first pass, then only changes.
    void sendProgMessages(const std::vector<ControlChannel *> &chans);
    void updateAll() override;

    int oscPort;
};

}  // namespace neb
