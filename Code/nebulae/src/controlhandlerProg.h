// controlhandlerProg.py: the programs bank. Every route of the .prog goes to
// the program as OSC on its port.
#pragma once

#include <string>

#include "controlhandlerEncoders.h"

namespace neb {

class ProgControlHandler : public EncoderControlHandler {
public:
    using EncoderControlHandler::EncoderControlHandler;

    std::string EngineMode() const override { return "programs"; }
};

}  // namespace neb
