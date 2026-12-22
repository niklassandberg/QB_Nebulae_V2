// controlhandlerPD.py: the Pure Data bank, OSC on a port as the programs bank;
// the same nebconfig block, as comment boxes.
#pragma once

#include <string>

#include "controlhandlerProg.h"

namespace neb {

class PDControlHandler : public ProgControlHandler {
public:
    using ProgControlHandler::ProgControlHandler;

    std::string engineMode() const override { return "puredata"; }
    std::string enginePrefix() const override { return "/pd"; }
};

}  // namespace neb
