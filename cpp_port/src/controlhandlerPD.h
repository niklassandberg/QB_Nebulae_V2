// controlhandlerPD.py: the Pure Data bank, OSC on a port as the programs bank
// (3000 unless its block has an oscport entry: [netreceive -u -b 3000] ->
// [oscparse] -> [list trim]); the same nebconfig block, as comment boxes.
#pragma once

#include <string>

#include "controlhandlerProg.h"

namespace neb {

constexpr int PD_PORT = 3000;

class PDControlHandler : public ProgControlHandler {
public:
    using ProgControlHandler::ProgControlHandler;

    std::string engineMode() const override { return "puredata"; }
};

}  // namespace neb
