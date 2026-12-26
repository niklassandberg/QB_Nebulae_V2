#include "inputs.h"
#include "nebassert.h"

#include "nebio.h"

namespace neb {

Switch::Switch(int aPin) : mPin(aPin) { nebio::Inputs(); }

void Switch::Update() {
    mPrev = mCurrent;
    mCurrent = nebio::gpio_level(mPin);
}

ShiftRegister::ShiftRegister() { nebio::Inputs(); }

void ShiftRegister::Update() {
    for (int i = 0; i < 8; ++i) mPrev[i] = mValues[i];
    mPulseEnd = mPulse;
    mPulse = 0;
    nebio::snapshot();
    int bits = nebio::sr_bits();
    for (int i = 0; i < 8; ++i) {
        mValues[i] = (bits >> i) & 1;
        if (mValues[i] == 0 && mPrev[i] == 0) mHidden &= ~(1u << i);
    }
}

int ShiftRegister::Slot(int aIndex) {
    if (aIndex < 0) aIndex += 8;
    NEB_ASSERT(aIndex >= 0 && aIndex < 8, "shift register bit %d", aIndex);
    return aIndex;
}

}  // namespace neb
