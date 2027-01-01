#include "leds.h"

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "ledlogic.h"
#include "log.h"
#include "nebio_bar.h"

namespace nebio {

namespace {

// PCA9685 registers
constexpr uint8_t kMode1 = 0x00;
constexpr uint8_t kMode2 = 0x01;
constexpr uint8_t kPrescale = 0xFE;
constexpr uint8_t kLed0OnL = 0x06;
constexpr uint8_t kRestart = 0x80;
constexpr uint8_t kAutoIncrement = 0x20;
constexpr uint8_t kSleep = 0x10;
constexpr uint8_t kAllCall = 0x01;
constexpr uint8_t kOutDrv = 0x04;

constexpr unsigned kResetLedPin = 12;
constexpr int kResetPwmHz = 150;
constexpr int kAnimFrameMs = 15;
// The PCA9685's I2C bus can come after nebio at boot: opened again this often.
constexpr int kReopenMs = 500;

// PCA9685 channels.
constexpr int kButtonChannel[4] = {9, 10, 11, 12};  // record, next, source, freeze
constexpr int kRgbChannel[4][3] = {
    {8, 0, 1},    // pitch_pos
    {13, 15, 14}, // pitch_neg
    {4, 3, 2},    // speed_pos
    {7, 5, 6},    // speed_neg
};
constexpr int kButtonReset = 4;
constexpr int kButtonNext = 1;    // the file LED (index in kButtonChannel)
constexpr int kButtonFreeze = 3;  // the freeze LED

void SleepMs(int aMs) { std::this_thread::sleep_for(std::chrono::milliseconds(aMs)); }

void SleepNs(int64_t aNs) {
    timespec ts;
    ts.tv_sec = aNs / 1000000000LL;
    ts.tv_nsec = aNs % 1000000000LL;
    clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, nullptr);
}


// kButtonChannel order (record, next, source, freeze) on the panel.
constexpr int kButtonPos[4] = {0, 1, 2, 4};
constexpr int kResetPos = 3;


}  // namespace

Pca9685::~Pca9685() { Close(); }

void Pca9685::Close() {
    if (mFd >= 0) ::close(mFd);
    mFd = -1;
}

bool Pca9685::WriteReg(uint8_t aReg, uint8_t aValue) {
    uint8_t buf[2] = {aReg, aValue};
    return ::write(mFd, buf, 2) == 2;
}

bool Pca9685::ReadReg(uint8_t aReg, uint8_t &aValue) {
    return ::write(mFd, &aReg, 1) == 1 && ::read(mFd, &aValue, 1) == 1;
}

bool Pca9685::Open(const char *aBus, int aAddress, double aPwmFreqHz, bool aQuiet) {
    Close();
    mFd = ::open(aBus, O_RDWR);
    if (mFd < 0 || ioctl(mFd, I2C_SLAVE, aAddress) < 0) {
        if (!aQuiet) LogError("could not open PCA9685 at %s 0x%02x", aBus, aAddress);
        Close();
        return false;
    }
    // Same init as Adafruit_PCA9685, plus register auto-increment.
    uint8_t mode1 = 0;
    bool ok = WriteReg(kMode2, kOutDrv) && WriteReg(kMode1, kAllCall | kAutoIncrement);
    SleepMs(5);
    ok = ok && ReadReg(kMode1, mode1);
    ok = ok && WriteReg(kMode1, (mode1 & ~kSleep) | kAutoIncrement);
    SleepMs(5);
    int prescale = static_cast<int>(std::floor(25000000.0 / 4096.0 / aPwmFreqHz - 1.0 + 0.5));
    uint8_t old = 0;
    ok = ok && ReadReg(kMode1, old);
    ok = ok && WriteReg(kMode1, (old & 0x7F) | kSleep);
    ok = ok && WriteReg(kPrescale, static_cast<uint8_t>(prescale));
    ok = ok && WriteReg(kMode1, old);
    SleepMs(5);
    ok = ok && WriteReg(kMode1, old | kRestart);
    if (!ok) {
        LogError("PCA9685 init failed");
        Close();
    }
    return ok;
}

// Fully off/on uses the full bit: else one tick of the other level every
// period (250 Hz edges). Stagger: channel n starts at n * 256, moved back so
// the pulse never wraps past 4095 (a wrapped pulse shows fully on).
bool Pca9685::WriteRange(const int *aOffValues, int aFirst, int aLast, bool aStagger) {
    if (mFd < 0) return false;
    uint8_t buf[1 + 16 * 4];
    int n = 0;
    buf[n++] = static_cast<uint8_t>(kLed0OnL + 4 * aFirst);
    for (int ch = aFirst; ch <= aLast; ++ch) {
        PwmRegisters(ch, aOffValues[ch], aStagger, buf + n);
        n += 4;
    }
    return ::write(mFd, buf, n) == n;
}


Leds &Leds::Instance() {
    static Leds *sLeds = new Leds();  // never destroyed, see GpioChip
    return *sLeds;
}

int Leds::Init() {
    if (mRunning) return mPcaOpen ? 0 : -1;
    for (int i = 0; i < 16; ++i) mStaged[i] = mCommitted[i] = mWritten[i] = kLedOff;
    mWrittenValid = false;
    mAnimating = false;
    mUiResetDuty = 100;

    mPca.Open("/dev/i2c-1", 0x40, 250.0);
    mPcaOpen = mPca.Ok();
    mResetLed.RequestOutputs({kResetLedPin}, 1);

    mStop = false;
    mRunning = true;
    mDirty = true;
    mThread = std::thread(&Leds::Run, this);
    mPwmThread = std::thread(&Leds::RunResetPwm, this);
    LogInfo("LEDs running (pca9685=%d reset=%d)", mPca.Ok(), mResetLed.Ok());
    return mPca.Ok() ? 0 : -1;
}

void Leds::Shutdown() {
    if (!mRunning) return;
    mStop = true;
    mCv.notify_all();
    mPwmCv.notify_all();
    if (mThread.joinable()) mThread.join();
    if (mPwmThread.joinable()) mPwmThread.join();
    mPca.Close();
    mPcaOpen = false;
    mResetLed.Release();
    mRunning = false;
}

void Leds::SetButton(int aId, double aBrightness) {
    if (aId == kButtonReset) {
        mUiResetDuty = ResetDuty(aBrightness);  // immediate, like GPIOLed
        mPwmCv.notify_all();
        return;
    }
    if (aId < 0 || aId > 3) return;
    std::lock_guard<std::mutex> lock(mMutex);
    mStaged[kButtonChannel[aId]] = ButtonOff(aBrightness);
}

void Leds::SetRgb(int aId, double aR, double aG, double aB, double aBrightness) {
    if (aId < 0 || aId > 3) return;
    std::lock_guard<std::mutex> lock(mMutex);
    if (mEngineOwned[aId]) return;  // the engine drives this LED (raw encoder)
    mStaged[kRgbChannel[aId][0]] = RgbOff(aR, aBrightness);
    mStaged[kRgbChannel[aId][1]] = RgbOff(aG, aBrightness);
    mStaged[kRgbChannel[aId][2]] = RgbOff(aB, aBrightness);
}

// Staged and committed at once: the engine's colours do not wait for Nebulae's
// next commit.
void Leds::ShowRgb(int aId, const int aOff[3]) {
    for (int k = 0; k < 3; ++k) mStaged[kRgbChannel[aId][k]] = mCommitted[kRgbChannel[aId][k]] = aOff[k];
    mDirty = true;
}

void Leds::SetEngineRgb(int aId, double aR, double aG, double aB) {
    if (aId < 0 || aId > 3) return;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        const double rgb[3] = {aR, aG, aB};
        for (int k = 0; k < 3; ++k) {
            double c = !(rgb[k] > 0) ? 0 : (rgb[k] > 4095 ? 4095 : rgb[k]);  // from the engine: clamp, NaN -> 0
            mEngineRgb[aId][k] = RgbOff(c, 1.0);
        }
        mEngineValid[aId] = true;
        if (!mEngineOwned[aId]) return;
        ShowRgb(aId, mEngineRgb[aId]);
    }
    mCv.notify_all();
}

void Leds::SetEngineOwned(int aId, bool aOwned) {
    if (aId < 0 || aId > 3) return;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mEngineOwned[aId] == aOwned) return;
        mEngineOwned[aId] = aOwned;
        if (!aOwned) return;  // Nebulae sets the LED on its next update
        const int off[3] = {kLedOff, kLedOff, kLedOff};
        ShowRgb(aId, mEngineValid[aId] ? mEngineRgb[aId] : off);
    }
    mCv.notify_all();
}

void Leds::ClearEngine() {
    std::lock_guard<std::mutex> lock(mMutex);
    for (bool &v : mEngineValid) v = false;
}

void Leds::Commit() {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        std::memcpy(mCommitted, mStaged, sizeof(mCommitted));
        mDirty = true;
    }
    mCv.notify_all();
}

void Leds::Animation(const std::string &aColor, const std::string &aBehavior) {
    double c[3] = {4095, 0, 1024};
    if (aColor == "booting") { c[0] = 4095; c[1] = 4095; c[2] = 4095; }
    else if (aColor == "loading") { c[0] = 0; c[1] = 0; c[2] = 4095; }
    else if (aColor == "loadingusb") { c[0] = 0; c[1] = 2047.5; c[2] = 2047.5; }  // blend(blue, green, 0.5)
    else if (aColor == "updating") { c[0] = 0; c[1] = 4095; c[2] = 0; }
    else if (aColor == "error") { c[0] = 4095; c[1] = 0; c[2] = 0; }
    else if (aColor == "calibration") { c[0] = 4095; c[1] = 3395; c[2] = 0; }
    else if (aColor == "wifi") { c[0] = 511; c[1] = 0; c[2] = 4095; }
    else if (aColor == "compiling") { c[0] = 4095; c[1] = 0; c[2] = 2600; }
    {
        std::lock_guard<std::mutex> lock(mMutex);
        std::memcpy(mAnimColor, c, sizeof(c));
        mAnimBehavior = aBehavior == "pulse" ? 1 : (aBehavior == "rainbow" ? 2 : 0);
        mAnimating = true;
        mDirty = true;
    }
    mCv.notify_all();
    mPwmCv.notify_all();
}

void Leds::SetPoint(double aPosition, double aSpread, double aSeconds) {
    if (aSpread > 1) aSpread = 1;
    // Also NaN.
    if (!(aSpread >= 0)) aSpread = 0;
    SetBar(aPosition, aSpread, aSeconds);
}

void Leds::SetProgress(double aFraction, double aSeconds) { SetBar(aFraction, -1, aSeconds); }

void Leds::SetBar(double aFraction, double aSpread, double aSeconds) {
    if (aFraction > 1) aFraction = 1;
    // Tenths of a second.
    aSeconds = std::floor(aSeconds * 10.0) / 10.0;
    // Also NaN: off.
    if (!(aFraction >= 0)) aFraction = -1;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mProgress = aFraction;
        mPointSpread = aSpread;
        mProgressTimed = aFraction >= 0 && aSeconds > 0;
        if (mProgressTimed)
            mProgressUntil = std::chrono::steady_clock::now() +
                             std::chrono::microseconds(static_cast<long long>(aSeconds * 1e6));
        mDirty = true;
    }
    mCv.notify_all();
    mPwmCv.notify_all();
}

void Leds::SetProgressShown(bool aShown) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mProgressShown == aShown) return;
        mProgressShown = aShown;
        mDirty = true;
    }
    mCv.notify_all();
    mPwmCv.notify_all();
}

void Leds::AnimationStop() {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mAnimating = false;
        mDirty = true;
    }
    mCv.notify_all();
    mPwmCv.notify_all();
}

void Leds::SetDim(double aDim) {
    if (!(aDim > 0)) aDim = 0;  // also NaN
    if (aDim > 1) aDim = 1;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mDim = aDim;
        mDirty = true;
    }
    mCv.notify_all();
    mPwmCv.notify_all();
}

void Leds::SetNoPwm(bool aOn) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mNoPwm = aOn;
        mDirty = true;
    }
    mCv.notify_all();
    mPwmCv.notify_all();
}

void Leds::SetStagger(bool aOn) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mStagger = aOn;
        mDirty = true;
    }
    mCv.notify_all();
}

void Leds::RenderAnimation(int aOut[16], int &aResetDutyOut) {
    timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    double secs = ts.tv_sec + ts.tv_nsec / 1e9;
    long long now = static_cast<long long>(std::llround(secs * 1000.0));

    double col[3] = {mAnimColor[0], mAnimColor[1], mAnimColor[2]};
    if (mAnimBehavior == 2) {
        double phaser = std::fmod(secs * 2.13, 1.0);
        double r, g, b;
        HsvToRgb(phaser, r, g, b);
        col[0] = static_cast<int>(r * 4095);
        col[1] = static_cast<int>(g * 4095);
        col[2] = static_cast<int>(b * 4095);
    }
    double bright[5];
    for (int i = 0; i < 5; ++i) {
        long long t = now + i * 200;
        if (mAnimBehavior == 1)
            bright[i] = std::fabs(static_cast<double>(now & 400) - 200.0) / 400.0;
        else
            bright[i] = std::fabs(std::fmod(static_cast<double>(t), 1000.0) / 500.0 - 1.0);
    }
    const int rgbBright[4] = {1, 2, 3, 4};  // pitch_pos, pitch_neg, speed_pos, speed_neg
    for (int id = 0; id < 4; ++id) {
        for (int k = 0; k < 3; ++k) aOut[kRgbChannel[id][k]] = RgbOff(col[k], bright[rgbBright[id]]);
    }
    const int buttonBright[4] = {0, 1, 2, 4};  // record, next, source, freeze
    for (int id = 0; id < 4; ++id) aOut[kButtonChannel[id]] = ButtonOff(bright[buttonBright[id]]);
    aResetDutyOut = ResetDuty(bright[3]);
}

void Leds::Run() {
    int out[16];
    auto nextOpen = std::chrono::steady_clock::now();
    while (!mStop) {
        int animDuty = 100;
        bool animating;
        {
            std::unique_lock<std::mutex> lock(mMutex);
            if (mAnimating)
                mCv.wait_for(lock, std::chrono::milliseconds(kAnimFrameMs), [&] { return mStop.load(); });
            else if (!mPcaOpen)
                mCv.wait_for(lock, std::chrono::milliseconds(kReopenMs),
                             [&] { return mDirty || mAnimating || mStop; });
            else if (mProgressTimed)
                mCv.wait_until(lock, mProgressUntil, [&] { return mDirty || mAnimating || mStop; });
            else
                mCv.wait(lock, [&] { return mDirty || mAnimating || mStop; });
            if (mStop) break;
            if (mProgressTimed && std::chrono::steady_clock::now() >= mProgressUntil) {
                mProgress = -1;
                mProgressTimed = false;
            }
            animating = mAnimating;
            if (animating)
                RenderAnimation(out, animDuty);
            else
                std::memcpy(out, mCommitted, sizeof(out));
            if (mProgress >= 0 && mProgressShown) {
                for (int id = 0; id < 4; ++id)
                    out[kButtonChannel[id]] =
                        ButtonOff(NebioBarBrightness(mProgress, mPointSpread, kButtonPos[id]));
            }
            mDirty = false;
        }
        if (animating) {
            mAnimResetDuty = animDuty;
            mPwmCv.notify_all();
        }
        if (!mPcaOpen) {
            auto now = std::chrono::steady_clock::now();
            if (now < nextOpen) continue;
            nextOpen = now + std::chrono::milliseconds(kReopenMs);
            if (!mPca.Open("/dev/i2c-1", 0x40, 250.0, true)) continue;
            mPcaOpen = true;
            mWrittenValid = false;
            LogInfo("PCA9685 opened");
        }

        // LEDs are active low, 4095 = off.
        double dim = mDim.load();
        const int noPwmCh[2] = {kButtonChannel[kButtonNext], kButtonChannel[kButtonFreeze]};
        int noPwmOut[2];
        for (int k = 0; k < 2; ++k)
            noPwmOut[k] = (dim > 0 && kLedOff - out[noPwmCh[k]] >= (kLedOff + 1) / 2) ? 0 : kLedOff;
        if (dim < 1.0) {
            for (int ch = 0; ch < 16; ++ch)
                out[ch] = kLedOff - static_cast<int>(std::lround((kLedOff - out[ch]) * dim));
        }
        if (mNoPwm) {
            for (int k = 0; k < 2; ++k) out[noPwmCh[k]] = noPwmOut[k];
        }
        // A stagger switch moves every channel's start: write all.
        const bool stagger = mStagger;
        if (stagger != mStaggered) {
            mStaggered = stagger;
            mWrittenValid = false;
        }

        // No PCA9685 sleep at dim 0: sleep drives the outputs low, and the
        // LEDs are active low.
        bool ok = true;
        for (int ch = 0; ch < 16;) {
            if (mWrittenValid && out[ch] == mWritten[ch]) {
                ++ch;
                continue;
            }
            int first = ch;
            while (ch < 16 && (!mWrittenValid || out[ch] != mWritten[ch])) ++ch;
            if (mPca.WriteRange(out, first, ch - 1, mStaggered))
                std::memcpy(mWritten + first, out + first, (ch - first) * sizeof(int));
            else
                ok = false;
        }
        if (ok) mWrittenValid = true;
    }
}

// Software PWM like RPi.GPIO: pin HIGH for duty% of each 1/150 s period.
void Leds::RunResetPwm() {
    const int64_t periodNs = 1000000000LL / kResetPwmHz;
    int lastLevel = -1;
    while (!mStop) {
        int duty;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (mProgress >= 0 && mProgressShown)
                duty = ResetDuty(NebioBarBrightness(mProgress, mPointSpread, kResetPos));
            else
                duty = mAnimating ? mAnimResetDuty.load() : mUiResetDuty.load();
        }
        // Dim: duty is the off (HIGH) part, so the on part is scaled.
        double dim = mDim.load();
        if (dim < 1.0) duty = 100 - static_cast<int>(std::lround((100 - duty) * dim));
        if (duty <= 0 || duty >= 100) {
            int level = duty >= 100 ? 1 : 0;
            if (level != lastLevel) mResetLed.Set(kResetLedPin, level);
            lastLevel = level;
            std::unique_lock<std::mutex> lock(mPwmMutex);
            mPwmCv.wait_for(lock, std::chrono::milliseconds(20));
            continue;
        }
        int64_t highNs = periodNs * duty / 100;
        mResetLed.Set(kResetLedPin, 1);
        SleepNs(highNs);
        mResetLed.Set(kResetLedPin, 0);
        SleepNs(periodNs - highNs);
        lastLevel = 0;
    }
}

}  // namespace nebio
