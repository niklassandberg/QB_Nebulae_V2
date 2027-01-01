// The Pure Data bank, OSC on its port like a program; Pd
// is the engine, as sclang.
#pragma once

#include <string>

#include "controls/controlhandlerEncoders.h"

namespace neb {

class PDControlHandler : public EncoderControlHandler {
public:
    using EncoderControlHandler::EncoderControlHandler;

    ControlMode EngineMode() const override { return ControlMode::PureData; }
    std::string EnginePrefix() const override { return "/pd"; }
    std::string EngineTarget() const override { return "pd"; }
};

}  // namespace neb
