// encoder.py: a rotary encoder, polled by nebio.
#pragma once

#include "classlogger.h"
#include "nebio.h"

namespace neb {

class EncoderWorker {
public:
    EncoderWorker(int pin_a, int pin_b) {
        nebio::inputs();
        id_ = nebio::encoder_id(pin_a, pin_b);
        if (id_ < 0) NLOG(log_, ERROR, "No nebio encoder on pins %d/%d", pin_a, pin_b);
    }
    void start() {}
    void stop() {}
    int get_steps() { return id_ < 0 ? 0 : nebio::encoder_steps(id_); }

private:
    int id_ = -1;
    Logger log_{"Worker"};
};

}  // namespace neb
