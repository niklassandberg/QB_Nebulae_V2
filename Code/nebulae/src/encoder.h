// encoder.py: a rotary encoder, polled by nebio.
#pragma once

#include "classlogger.h"
#include "nebio.h"

namespace neb {

class EncoderWorker {
public:
    EncoderWorker(int aPinA, int aPinB) {
        nebio::Inputs();
        mId = nebio::encoder_id(aPinA, aPinB);
        if (mId < 0) NLOG(mLog, ERROR, "No nebio encoder on pins %d/%d", aPinA, aPinB);
    }
    void Start() {}
    void Stop() {}
    int GetSteps() { return mId < 0 ? 0 : nebio::encoder_steps(mId); }

private:
    int mId = -1;
    Logger mLog{"Worker"};
};

}  // namespace neb
