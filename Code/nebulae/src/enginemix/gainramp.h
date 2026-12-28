// A gain that moves in a straight line to its target, sample by sample. The
// main thread sets the target (Set), JACK's process thread mixes with it
// (Mix): no lock in between, Set's values are published by a sequence number.
#pragma once

#include <atomic>
#include <cmath>

namespace neb {

class GainRamp {
public:
    // To aGain in aFrames (0: at once).
    void Set(float aGain, int aFrames) { Publish(aGain, aFrames, false); }

    // As Set, but the ramp waits until the input's first sound (a sample over
    // aThreshold); Sounded() tells when it came. A later Set replaces it.
    void SetAtSound(float aGain, int aFrames, float aThreshold) {
        mThreshold.store(aThreshold, std::memory_order_relaxed);
        Publish(aGain, aFrames, true);
    }

    bool Sounded() const { return mSounded.load(std::memory_order_acquire); }

    // Adds aIn times the gain to aOut (both channels); the process thread only.
    void Mix(const float *aInL, const float *aInR, float *aOutL, float *aOutR, int aFrames) {
        Take();
        if (mWaiting) {
            if (!HasSound(aInL, aInR, aFrames)) return;
            mWaiting = false;
            StartRamp(mWaitFrames);
            mSounded.store(true, std::memory_order_release);
        }
        if (mLeft == 0 && mGain == 0.0f) return;
        for (int i = 0; i < aFrames; ++i) {
            if (mLeft > 0) mGain = --mLeft == 0 ? mGoal : mGain + mStep;
            aOutL[i] += aInL[i] * mGain;
            aOutR[i] += aInR[i] * mGain;
        }
    }

    // The process thread's gain (the tests).
    float Gain() const { return mGain; }

private:
    void Publish(float aGain, int aFrames, bool aAtSound) {
        mSounded.store(false, std::memory_order_relaxed);
        mTarget.store(aGain, std::memory_order_relaxed);
        mFrames.store(aFrames, std::memory_order_relaxed);
        mAtSound.store(aAtSound, std::memory_order_relaxed);
        mSeq.fetch_add(1, std::memory_order_release);
    }

    void Take() {
        unsigned seq = mSeq.load(std::memory_order_acquire);
        if (seq == mSeen) return;
        mSeen = seq;
        mGoal = mTarget.load(std::memory_order_relaxed);
        int frames = mFrames.load(std::memory_order_relaxed);
        mWaiting = mAtSound.load(std::memory_order_relaxed);
        if (mWaiting) {
            mWaitThreshold = mThreshold.load(std::memory_order_relaxed);
            mWaitFrames = frames;
            mLeft = 0;
            // Silent while waiting: a Set(0) published just before may never
            // have been taken.
            mGain = 0.0f;
            return;
        }
        StartRamp(frames);
    }

    void StartRamp(int aFrames) {
        mLeft = aFrames > 0 ? aFrames : 0;
        if (mLeft == 0)
            mGain = mGoal;
        else
            mStep = (mGoal - mGain) / mLeft;
    }

    bool HasSound(const float *aInL, const float *aInR, int aFrames) const {
        for (int i = 0; i < aFrames; ++i)
            if (std::fabs(aInL[i]) > mWaitThreshold || std::fabs(aInR[i]) > mWaitThreshold) return true;
        return false;
    }

    std::atomic<float> mTarget{0.0f}, mThreshold{0.0f};
    std::atomic<int> mFrames{0};
    std::atomic<bool> mAtSound{false}, mSounded{false};
    std::atomic<unsigned> mSeq{0};
    // The process thread's own.
    unsigned mSeen = 0;
    float mGain = 0.0f, mGoal = 0.0f, mStep = 0.0f, mWaitThreshold = 0.0f;
    int mLeft = 0, mWaitFrames = 0;
    bool mWaiting = false;
};

}  // namespace neb
