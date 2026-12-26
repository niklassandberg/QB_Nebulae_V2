// switch.py and shiftregister.py: the GPIO inputs and the CD4021 shift
// register, read from nebio's snapshot.
#pragma once

namespace neb {

// GPIO input with pull-up (gates and encoder clicks).
class Switch {
public:
    explicit Switch(int aPin);
    void Update();
    bool RisingEdge() const { return mCurrent == 0 && mPrev == 1; }
    bool FallingEdge() const { return mCurrent == 1 && mPrev == 0; }
    bool State() const { return mCurrent != 1; }
    bool PrevState() const { return mPrev != 1; }
    int Pin() const { return mPin; }

private:
    int mPin;
    int mPrev = 1;
    int mCurrent = 1;
};

constexpr int kPinNext = 7;
constexpr int kPinSourceGate = 6;
constexpr int kPinSource = 5;
constexpr int kPinFreeze = 4;
constexpr int kPinRecord = 3;
constexpr int kPinReset = 0;

// update() takes one snapshot of all inputs, so every channel read in the
// same updateAll() sees the same state.
class ShiftRegister {
public:
    ShiftRegister();
    void Update();
    bool RisingEdge(int aIndex) const { return State(aIndex) && !PrevState(aIndex) && At(mPrev, aIndex) != -1; }
    bool FallingEdge(int aIndex) const { return !State(aIndex) && PrevState(aIndex); }
    bool State(int aIndex) const {
        if (Bit(mPulse, aIndex)) return true;
        return !Bit(mPulseEnd, aIndex) && !Bit(mHidden, aIndex) && RawState(aIndex);
    }
    bool PrevState(int aIndex) const {
        if (Bit(mPulseEnd, aIndex)) return true;
        return !Bit(mPulse, aIndex) && !Bit(mHidden, aIndex) && At(mPrev, aIndex) == 1;
    }
    // The button as it is, also when hidden.
    bool RawState(int aIndex) const { return At(mValues, aIndex) == 1; }
    bool RawPrevState(int aIndex) const { return At(mPrev, aIndex) == 1; }
    bool RawRisingEdge(int aIndex) const { return At(mValues, aIndex) == 1 && At(mPrev, aIndex) == 0; }
    // Reads as released until the button is up (the pass after its release,
    // so the release is no edge either): the button combination's buttons.
    void Hide(int aIndex) { mHidden |= 1u << Slot(aIndex); }
    // A hidden button's press given back: pressed this pass, released the next.
    void Replay(int aIndex) { mPulse |= 1u << Slot(aIndex); }

private:
    static int Slot(int aIndex);  // Python list index (negative from the end)
    static int At(const int (&aV)[8], int aIndex) { return aV[Slot(aIndex)]; }
    static bool Bit(unsigned aBits, int aIndex) { return aBits & (1u << Slot(aIndex)); }
    int mValues[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    int mPrev[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    unsigned mHidden = 0;
    unsigned mPulse = 0, mPulseEnd = 0;  // Replay(): this pass pressed, then released
};

}  // namespace neb
