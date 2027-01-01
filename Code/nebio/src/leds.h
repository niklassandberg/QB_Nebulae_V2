// PCA9685 LED driver (I2C) + reset LED (GPIO 12 software PWM). Nebulae stages
// values and commits; the LED thread writes the changed channels.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "gpio.h"

namespace nebio {

class Pca9685 {
public:
    ~Pca9685();
    // quiet: no error log (the LED thread's retries).
    bool Open(const char *aBus, int aAddress, double aPwmFreqHz, bool aQuiet = false);
    void Close();
    bool Ok() const { return mFd >= 0; }
    // Writes OFF values for channels [first, last] in one transaction (pulses
    // start at 0, or at channel * 256 with stagger; 4095 and 0 use the full
    // OFF/ON bit, so those outputs are static).
    bool WriteRange(const int *aOffValues, int aFirst, int aLast, bool aStagger);

private:
    bool WriteReg(uint8_t aReg, uint8_t aValue);
    bool ReadReg(uint8_t aReg, uint8_t &aValue);
    int mFd = -1;
};

class Leds {
public:
    static Leds &Instance();

    int Init();
    void Shutdown();

    void SetButton(int aId, double aBrightness);
    void SetRgb(int aId, double aR, double aG, double aB, double aBrightness);
    void Commit();
    void Animation(const std::string &aColor, const std::string &aBehavior);
    void AnimationStop();
    void SetDim(double aDim);
    // File and freeze LEDs: on from half brightness, else off.
    void SetNoPwm(bool aOn);
    void SetStagger(bool aOn);
    // A bar on the five button LEDs (record, file, source, reset, freeze):
    // 0..1, the LED at the bar's end dimmed in between; < 0: off, the LEDs
    // back to whoever drives them. Over the UI's values and an animation.
    // seconds > 0: off by itself that long after the last call.
    void SetProgress(double aFraction, double aSeconds = 0);
    // One point on the same five LEDs instead of a bar: position 0..1 (0 =
    // record, 1 = freeze), spread 0..1 how far it fades to the neighbours.
    // Shares the bar's takeover: either one is shown.
    void SetPoint(double aPosition, double aSpread, double aSeconds = 0);
    // Off while Nebulae needs the button LEDs itself (instr selector,
    // secondary controls): the bar or point is kept, not shown.
    void SetProgressShown(bool aShown);

    // Remembered always, shown while the engine owns the LED.
    void SetEngineRgb(int aId, double aR, double aG, double aB);
    void SetEngineOwned(int aId, bool aOwned);
    void ClearEngine();  // new instrument: forget the engine's colours

private:
    Leds() = default;
    void Run();
    void RunResetPwm();
    void RenderAnimation(int aOut[16], int &aResetDuty);
    void ShowRgb(int aId, const int aOff[3]);  // caller holds mMutex

    Pca9685 mPca;
    GpioLines mResetLed;
    std::thread mThread;
    std::thread mPwmThread;
    std::atomic<bool> mRunning{false};
    // The PCA9685 is open (mPca is the LED thread's once it runs).
    std::atomic<bool> mPcaOpen{false};
    std::atomic<bool> mStop{false};

    std::mutex mMutex;
    std::condition_variable mCv;
    bool mDirty = false;
    int mStaged[16];
    int mCommitted[16];
    int mWritten[16];
    bool mWrittenValid = false;

    // the engine's RGB colours (as PCA9685 off values), guarded by mMutex
    int mEngineRgb[4][3];
    bool mEngineValid[4] = {false, false, false, false};
    bool mEngineOwned[4] = {false, false, false, false};

    // Animation
    bool mAnimating = false;
    double mAnimColor[3] = {0, 0, 0};
    int mAnimBehavior = 0;  // 0 cycle, 1 pulse, 2 rainbow

    // Reset LED: duty in percent the pin is HIGH (LED is active low), as RPi.GPIO PWM.
    std::atomic<int> mUiResetDuty{100};
    std::atomic<int> mAnimResetDuty{100};
    std::atomic<double> mDim{1.0};
    std::atomic<bool> mNoPwm{false};
    std::atomic<bool> mStagger{false};
    void SetBar(double aFraction, double aSpread, double aSeconds);

    double mProgress = -1.0;  // mMutex
    double mPointSpread = -1.0;  // mMutex; < 0: a bar, else a point
    bool mProgressShown = true;  // mMutex
    bool mProgressTimed = false;  // mMutex
    std::chrono::steady_clock::time_point mProgressUntil;  // mMutex
    bool mStaggered = false;  // LED thread only: channels written staggered
    std::mutex mPwmMutex;
    std::condition_variable mPwmCv;
};

}  // namespace nebio
