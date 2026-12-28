// A rotary encoder, polled by nebio.
#pragma once

#include "util/classlogger.h"
#include "host/nebio.h"

namespace neb {

class EncoderWorker {
public:
    EncoderWorker(int aPinA, int aPinB) {
        nebio::Inputs();
        mId = nebio::EncoderId(aPinA, aPinB);
        if (mId < 0) NLOG(mLog, ERROR, "No nebio encoder on pins %d/%d", aPinA, aPinB);
    }
    void Start() {}
    void Stop() {}
    int GetSteps() { return mId < 0 ? 0 : nebio::EncoderSteps(mId); }

private:
    int mId = -1;
    Logger mLog{"Worker"};
};

}  // namespace neb
