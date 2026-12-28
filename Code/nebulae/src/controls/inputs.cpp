#include "controls/inputs.h"
#include "util/nebassert.h"

#include "host/nebio.h"

namespace neb {

Switch::Switch(int aPin) : mPin(aPin) { nebio::Inputs(); }

void Switch::Update() {
    mPrev = mCurrent;
    mCurrent = nebio::GpioLevel(mPin);
}

ShiftRegister::ShiftRegister() { nebio::Inputs(); }

void ShiftRegister::Update() {
    for (int i = 0; i < 8; ++i) mPrev[i] = mValues[i];
    mPulseEnd = mPulse;
    mPulse = 0;
    nebio::Snapshot();
    int bits = nebio::SrBits();
    for (int i = 0; i < 8; ++i) {
        mValues[i] = (bits >> i) & 1;
        if (mValues[i] == 0 && mPrev[i] == 0) mHidden &= ~(1u << i);
    }
}

int ShiftRegister::Slot(int aIndex) {
    NEB_ASSERT(aIndex >= 0 && aIndex < 8, "shift register bit %d", aIndex);
    return aIndex;
}

}  // namespace neb
