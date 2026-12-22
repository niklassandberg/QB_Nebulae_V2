// controlhandlerProg.py: the programs bank. Every route of the .prog goes to
// the program as OSC on its port. Base of the Pd bank too, whose engine is OSC
// on a port as well.
#pragma once

#include <string>

#include "controlhandlerEncoders.h"

namespace neb {

class ProgControlHandler : public EncoderControlHandler {
public:
    ProgControlHandler(Csound *csound, const Value &numberFiles, const OrderedDict *configData, std::string instr,
                       std::string bank, int oscPort, HandlerEnv env = HandlerEnv());

    void closeSockets() override;
    std::string engineMode() const override { return "programs"; }
    std::string engineTarget() const override { return "osc"; }
    void sendPath(const std::string &path, double value) override;
    void enterNormalMode() override;

    int oscPort;
};

}  // namespace neb
