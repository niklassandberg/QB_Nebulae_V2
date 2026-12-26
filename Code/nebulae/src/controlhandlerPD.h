// controlhandlerPD.py: the Pure Data bank, OSC on its port like a program; Pd
// is the engine, as sclang.
#pragma once

#include <string>

#include "controlhandlerEncoders.h"

namespace neb {

class PDControlHandler : public EncoderControlHandler {
public:
    using EncoderControlHandler::EncoderControlHandler;

    std::string EngineMode() const override { return "puredata"; }
    std::string EnginePrefix() const override { return "/pd"; }
};

}  // namespace neb
