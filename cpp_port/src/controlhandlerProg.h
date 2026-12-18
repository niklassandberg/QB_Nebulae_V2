// controlhandlerProg.py: the programs bank. Every route of the .prog goes to
// the program as OSC.
#pragma once

#include <set>
#include <string>

#include "controlhandlerEncoders.h"

namespace neb {

class ProgControlHandler : public EncoderControlHandler {
public:
    ProgControlHandler(Csound *csound, const Value &numberFiles, const OrderedDict *configData, std::string instr,
                       std::string bank, int oscPort, HandlerEnv env = HandlerEnv());

    void closeSockets() override;
    // Nebulae saves what it sends; /neb/save is for a program's own values.
    void saveInstrument() override;
    void sendPath(const std::string &path, double value) override;
    const std::set<std::string> &reservedPaths() const override { return PROG_RESERVED_PATHS; }
    void enterProgramsMode();
    void enterNormalMode() override { enterProgramsMode(); }

    int oscPort;
};

}  // namespace neb
