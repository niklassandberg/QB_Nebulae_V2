// The programs bank. Every route of the .prog goes to
// the program as OSC on its port.
#pragma once

#include <string>

#include "controls/controlhandlerEncoders.h"

namespace neb {

class ProgControlHandler : public EncoderControlHandler {
public:
    using EncoderControlHandler::EncoderControlHandler;

    ControlMode EngineMode() const override { return ControlMode::Programs; }
    bool DefaultSends() const override { return false; }
};

}  // namespace neb
