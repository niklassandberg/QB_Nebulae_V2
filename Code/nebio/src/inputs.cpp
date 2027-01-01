#include "inputs.h"

#include <time.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#include "gpiomem.h"
#include "links.h"
#include "log.h"

namespace nebio {

namespace {

// BCM pin numbers.
constexpr unsigned kSrData = 5;
constexpr unsigned kSrLatch = 15;
constexpr unsigned kSrClock = 14;
constexpr unsigned kEolPin = 16;
constexpr unsigned kClickPitch = 22;
constexpr unsigned kClickSpeed = 26;
// Per encoder id (0 = pitch, 1 = speed).
constexpr unsigned kEncClick[2] = {kClickPitch, kClickSpeed};
constexpr const char *kEncName[2] = {"pitch", "speed"};
const std::vector<unsigned> kGates = {4, 25, 23, 24};  // freeze, reset, next, record
// NOTE: GPIO 7/8 (POT/CV select) are the SPI chip selects and
// are owned by the spidev driver, so they are deliberately not touched here.

constexpr int kSrGateBit = 6;        // source gate arrives through the shift register
constexpr uint32_t kSpiHz = 1000000;  // MCP3208.py
// POT channels 3 and 4 have no knob: not read.
constexpr uint8_t kPotChannels = 0b11100111;

// The CD4021 needs a few hundred ns per latch/clock level at 3.3 V.
constexpr int64_t kFastPulseNs = 1000;
// Self-check before switching to fast GPIO: reads compared both ways.
constexpr int kFastCheckRounds = 50;
constexpr int kFastCheckMaxMismatch = 5;  // inputs may change between the two reads

int64_t NowNs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

bool IsGate(unsigned aPin) {
    for (unsigned g : kGates)
        if (g == aPin) return true;
    return false;
}

}  // namespace

Inputs &Inputs::Instance() {
    static Inputs *sInputs = new Inputs();  // never destroyed, see GpioChip
    return *sInputs;
}

int Inputs::SetRates(int aScanHz, int aDigitalHz, int aAdcHz) {
    InputRates rates;
    if (!ComputeInputRates(aScanHz, aDigitalHz, aAdcHz, rates)) {
        LogError("invalid input rates: scan %d Hz (allowed %d-%d), digital %d Hz and adc %d Hz "
                 "(allowed 1-scan)", aScanHz, kMinScanHz, kMaxScanHz, aDigitalHz, aAdcHz);
        return -1;
    }
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mScanPeriodUs.store(rates.scanPeriodUs, std::memory_order_relaxed);
        mDigitalEveryNth.store(rates.digitalNth, std::memory_order_relaxed);
        mAdcEveryNth.store(rates.adcNth, std::memory_order_relaxed);
        ApplyDebounce(rates.scanPeriodUs, rates.digitalNth);
    }
    LogInfo("input rates: scan (encoders) %d Hz, digital %d Hz, adc %d Hz", this->ScanHz(),
            this->DigitalHz(), this->AdcHz());
    return 0;
}

int Inputs::ScanHz() const { return 1000000 / mScanPeriodUs.load(std::memory_order_relaxed); }

int Inputs::DigitalHz() const {
    return 1000000 / mScanPeriodUs.load(std::memory_order_relaxed) /
           mDigitalEveryNth.load(std::memory_order_relaxed);
}

int Inputs::AdcHz() const {
    return 1000000 / mScanPeriodUs.load(std::memory_order_relaxed) /
           mAdcEveryNth.load(std::memory_order_relaxed);
}

// Debounce counts are in digital reads; keep the button debounce time at
// kButtonDebounceUs whatever the rates are. Caller holds mMutex.
void Inputs::ApplyDebounce(int aScanPeriodUs, int aDigitalNth) {
    int need = DebounceReads(aScanPeriodUs, aDigitalNth);
    for (int i = 0; i < 8; ++i) mSrDebounce[i].need = i == kSrGateBit ? 0 : need;
    for (int s = 0; s < mSlotCount; ++s)
        if (mPinDebounce[s].need > 0) mPinDebounce[s].need = need;
}

int Inputs::PinSlot(int aPin) const {
    if (aPin < 0 || aPin >= 64) return -1;
    return mSlotOfPin[aPin];
}

int Inputs::Init() {
    if (mRunning) return 0;
    if (!GpioChip::Instance().Get()) return -1;

    for (int &s : mSlotOfPin) s = -1;
    mSlotCount = 0;

    mSrOut.RequestOutputs({kSrLatch, kSrClock}, 0);
    mSrIn.RequestInputs({kSrData}, Bias::Off, false);
    mEolOut.RequestOutputs({kEolPin}, 0);

    mGatesPolled = !mEdges.RequestInputs(kGates, Bias::PullUp, true);
    std::vector<unsigned> polledPins = {kClickPitch, kClickSpeed};
    // state = level(27) | level(17) << 1 and level(13) | level(6) << 1.
    mEnc[0].pinA = 27;
    mEnc[0].pinB = 17;
    mEnc[1].pinA = 13;
    mEnc[1].pinB = 6;
    for (const Encoder &e : mEnc) {
        polledPins.push_back(e.pinA);
        polledPins.push_back(e.pinB);
    }
    if (mGatesPolled) {
        LogInfo("edge events not available, polling the gate inputs instead");
        polledPins.insert(polledPins.end(), kGates.begin(), kGates.end());
    }
    mPolled.RequestInputs(polledPins, Bias::PullUp, false);

    mAdc[0].Open("/dev/spidev0.0", kSpiHz);
    mAdc[1].Open("/dev/spidev0.1", kSpiHz);
    mAdc[1].SetChannelMask(kPotChannels);

    // Slots for the pins Nebulae reads from the snapshot.
    auto addSlot = [&](unsigned aPin, int aDebounce) {
        int s = mSlotCount++;
        mSlotOfPin[aPin] = s;
        mSlotPin[s] = static_cast<int>(aPin);
        mPinDebounce[s] = Debounce();
        mPinDebounce[s].need = aDebounce;
    };
    addSlot(kClickPitch, 1);  // debounced; ApplyDebounce() sets the scan count
    addSlot(kClickSpeed, 1);
    for (unsigned g : kGates) addSlot(g, 0);  // gates: no debounce
    for (int i = 0; i < 8; ++i) mSrDebounce[i] = Debounce();
    {
        std::lock_guard<std::mutex> lock(mMutex);
        ApplyDebounce(mScanPeriodUs.load(std::memory_order_relaxed),
                      mDigitalEveryNth.load(std::memory_order_relaxed));
    }

    // Real levels: a button held at boot is seen at once.
    for (int s = 0; s < mSlotCount; ++s) {
        unsigned pin = static_cast<unsigned>(mSlotPin[s]);
        int level = mPolled.Get(pin);
        if (level < 0) level = mEdges.Get(pin);
        if (level < 0) level = 1;  // pulled up = released
        mPinDebounce[s].raw = mPinDebounce[s].stable = level;
        mPinDebounce[s].count = mPinDebounce[s].need;
        mPinBits[s].Reset(level);
        mSnapPin[s] = level;
    }
    for (size_t g = 0; g < kGates.size(); ++g) {
        mGateHold[g].stable = mSnapPin[PinSlot(static_cast<int>(kGates[g]))];
        mGateHold[g].untilNs = 0;
    }
    if (!mGatesPolled && !mGateIrq && !mEdges.SetEdgeDetection(false)) mGateIrq = true;
    // Shift register starts at 0 and needs a stable read.
    for (int i = 0; i < 8; ++i) mSrBits[i].Reset(0);
    mSnapSr = 0;

    for (Encoder &e : mEnc) {
        int a = mPolled.Get(e.pinA), b = mPolled.Get(e.pinB);
        e.Reset((a > 0 ? 1 : 0) | ((b > 0 ? 1 : 0) << 1));
        e.steps = 0;
    }

    mStop = false;
    mRunning = true;
    mLastStatNs = NowNs();
    mThread = std::thread(&Inputs::Run, this);
    if (!mGatesPolled) mEdgeThread = std::thread(&Inputs::RunEdges, this);
    LogInfo("inputs running (sr=%d clicks/enc=%d gates=%s adc cv=%d pot=%d)", mSrIn.Ok(),
            mPolled.Ok(), GateInterrupts() ? "events" : "polled", mAdc[0].Ok(), mAdc[1].Ok());
    return 0;
}

void Inputs::Shutdown() {
    if (!mRunning) return;
    mStop = true;
    mAdcCv.notify_all();
    if (mThread.joinable()) mThread.join();
    if (mEdgeThread.joinable()) mEdgeThread.join();
    mSrOut.Release();
    mSrIn.Release();
    mPolled.Release();
    mEdges.Release();
    mEolOut.Release();
    mAdc[0].Close();
    mAdc[1].Close();
    mRunning = false;
}

bool Inputs::ReadShiftRegister(uint8_t &aBits) {
    if (!mSrOut.Ok() || !mSrIn.Ok()) return false;
    // Pulse latch, then clock out 8 bits.
    mSrOut.Set(kSrLatch, 1);
    mSrOut.Set(kSrLatch, 0);
    aBits = 0;
    for (int i = 0; i < 8; ++i) {
        mSrOut.Set(kSrClock, 0);
        if (mSrIn.Get(kSrData) == 1) aBits |= static_cast<uint8_t>(1 << i);
        mSrOut.Set(kSrClock, 1);
    }
    return true;
}

namespace {

// Busy-waits at least ns (vDSO clock, no syscall).
void SpinNs(int64_t aNs) {
    int64_t end = NowNs() + aNs;
    while (NowNs() < end) {
    }
}

}  // namespace

// Same sequence as ReadShiftRegister(), through /dev/gpiomem, every level held
// for at least kFastPulseNs.
bool Inputs::ReadShiftRegisterFast(uint8_t &aBits) {
    GpioMem &m = GpioMem::Instance();
    const uint32_t latch = 1u << kSrLatch, clock = 1u << kSrClock, data = 1u << kSrData;
    m.Write(latch, 0);
    SpinNs(kFastPulseNs);
    m.Write(0, latch);
    SpinNs(kFastPulseNs);
    aBits = 0;
    for (int i = 0; i < 8; ++i) {
        m.Write(0, clock);
        SpinNs(kFastPulseNs);
        if (m.Levels() & data) aBits |= static_cast<uint8_t>(1 << i);
        m.Write(clock, 0);
        SpinNs(kFastPulseNs);
    }
    return true;
}

// Returns the whole level register (GPIO 0-31), the gates are in it too.
uint32_t Inputs::ReadPolledFast(const std::vector<unsigned> &aPins, std::vector<int> &aLevels) {
    uint32_t lev = GpioMem::Instance().Levels();
    aLevels.resize(aPins.size());
    for (size_t i = 0; i < aPins.size(); ++i) aLevels[i] = (lev >> aPins[i]) & 1;
    return lev;
}

// Runs in the input thread (so nothing else clocks the shift register).
bool Inputs::FastSelfCheck() {
    const std::vector<unsigned> &pins = mPolled.Pins();
    std::vector<int> slow, fast;
    int srMismatch = 0, pinMismatch = 0;
    for (int r = 0; r < kFastCheckRounds; ++r) {
        uint8_t a = 0, b = 0;
        if (!ReadShiftRegister(a) || !ReadShiftRegisterFast(b)) return false;
        if (a != b) ++srMismatch;
        if (!mPolled.GetAll(slow)) return false;
        ReadPolledFast(pins, fast);
        if (slow != fast) ++pinMismatch;
    }
    if (srMismatch > kFastCheckMaxMismatch || pinMismatch > kFastCheckMaxMismatch) {
        LogError("fast GPIO self-check failed (%d/%d shift register and %d/%d pin reads differ), "
                 "staying on libgpiod", srMismatch, kFastCheckRounds, pinMismatch, kFastCheckRounds);
        return false;
    }
    LogInfo("fast GPIO self-check ok (%d/%d and %d/%d reads differ)", srMismatch, kFastCheckRounds,
            pinMismatch, kFastCheckRounds);
    return true;
}

int Inputs::SetFastGpio(bool aOn) {
    if (!aOn) {
        mFastGpio.store(false, std::memory_order_relaxed);
        LogInfo("fast GPIO off (libgpiod)");
        return 0;
    }
    if (!mRunning || !mSrOut.Ok() || !mSrIn.Ok() || !mPolled.Ok()) {
        LogError("fast GPIO: inputs not running");
        return -1;
    }
    GpioMem &m = GpioMem::Instance();
    if (!m.Open()) return -1;
    // Only switch if the pins are set up the way libgpiod requested them:
    // latch/clock outputs, data and polled pins inputs. Read only.
    if (m.Function(kSrLatch) != 1 || m.Function(kSrClock) != 1 || m.Function(kSrData) != 0) {
        LogError("fast GPIO: unexpected pin functions (latch %d, clock %d, data %d)",
                 m.Function(kSrLatch), m.Function(kSrClock), m.Function(kSrData));
        return -1;
    }
    for (unsigned p : mPolled.Pins()) {
        if (p > 31 || m.Function(p) != 0) {
            LogError("fast GPIO: pin %u is not an input (function %d)", p, m.Function(p));
            return -1;
        }
    }
    m.SetWritable((1u << kSrLatch) | (1u << kSrClock));
    // The input thread runs the self-check at the start of its next scan.
    mFastResult.store(0);
    mFastRequest.store(true);
    for (int i = 0; i < 200 && mFastRequest.load(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (mFastRequest.load()) {
        mFastRequest.store(false);
        LogError("fast GPIO: self-check did not run");
        return -1;
    }
    return mFastResult.load() == 1 ? 0 : -1;
}

void Inputs::Run() {
    std::vector<int> levels;
    const std::vector<unsigned> &polledPins = mPolled.Pins();
    uint64_t tick = 0;
    int64_t next = NowNs();
    while (!mStop) {
        int64_t start = NowNs();

        // Relaxed: one scan with mixed old/new rates is harmless.
        const int periodUs = mScanPeriodUs.load(std::memory_order_relaxed);
        const int digitalNth = mDigitalEveryNth.load(std::memory_order_relaxed);
        const int adcNth = mAdcEveryNth.load(std::memory_order_relaxed);
        bool digitalScan = (tick % static_cast<uint64_t>(digitalNth)) == 0;
        bool adcScan = (tick % static_cast<uint64_t>(adcNth)) == 0;

        if (mFastRequest.load(std::memory_order_relaxed)) {  // from SetFastGpio(true)
            bool ok = FastSelfCheck();
            mFastGpio.store(ok, std::memory_order_relaxed);
            mFastResult.store(ok ? 1 : -1);
            mFastRequest.store(false);
            if (ok) LogInfo("fast GPIO on (/dev/gpiomem, %s)", GpioMem::Instance().Board().c_str());
        }
        const bool fast = mFastGpio.load(std::memory_order_relaxed);

        uint8_t sr = 0;
        bool srOk = digitalScan && (fast ? ReadShiftRegisterFast(sr) : ReadShiftRegister(sr));
        // One read for all polled pins (encoders and clicks share the request).
        bool polledOk = true;
        uint32_t gpioWord = 0;  // all GPIO 0-31, fast mode only
        if (fast)
            gpioWord = ReadPolledFast(polledPins, levels);
        else
            polledOk = mPolled.GetAll(levels);
        uint16_t codes[2][8] = {};  // channels not read (see kPotChannels) stay 0
        int clickLevel[2] = {-1, -1};  // debounced click levels, -1 = not read this scan
        bool adcOk[2] = {false, false};
        if (adcScan) {
            adcOk[0] = mAdc[0].ReadAll(codes[0]);
            adcOk[1] = mAdc[1].ReadAll(codes[1]);
        }
        // Polled gates are read on every scan, not only the digital ones:
        // a short trigger is missed only when shorter than one scan.
        int gateLevel[4];
        const bool gatesRead = !GateInterrupts() &&
                               ReadGates(fast ? &gpioWord : nullptr, polledPins, levels, gateLevel);
        const int64_t holdNs = mGateHoldoffUs.load(std::memory_order_relaxed) * 1000LL;

        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (srOk) {
                for (int i = 0; i < 8; ++i) mSrBits[i].Transition(mSrDebounce[i].Feed((sr >> i) & 1));
            }
            if (gatesRead) {
                for (size_t g = 0; g < kGates.size(); ++g) {
                    int s = PinSlot(static_cast<int>(kGates[g]));
                    mPinBits[s].Transition(mGateHold[g].Feed(gateLevel[g], start, holdNs));
                }
            }
            if (polledOk && digitalScan) {
                for (size_t i = 0; i < polledPins.size(); ++i) {
                    int s = PinSlot(static_cast<int>(polledPins[i]));
                    if (s >= 0 && !IsGate(polledPins[i]))  // gates: above
                        mPinBits[s].Transition(mPinDebounce[s].Feed(levels[i]));
                }
                for (int id = 0; id < 2; ++id) {
                    int s = PinSlot(static_cast<int>(kEncClick[id]));
                    if (s >= 0) clickLevel[id] = mPinDebounce[s].stable;
                }
            }
            if (adcScan) {
                for (int d = 0; d < 2; ++d) {
                    if (adcOk[d]) std::memcpy(mAdcLive[d], codes[d], sizeof(codes[d]));
                }
                ++mAdcGen;
            }
        }
        if (adcScan) mAdcCv.notify_all();

        if (polledOk) {
            for (Encoder &e : mEnc) {
                int a = 0, b = 0;
                for (size_t i = 0; i < polledPins.size(); ++i) {
                    if (polledPins[i] == e.pinA) a = levels[i];
                    if (polledPins[i] == e.pinB) b = levels[i];
                }
                e.Update(a | (b << 1));
            }
        }
        if (mAnyRaw.load(std::memory_order_relaxed)) SendRawEncoders(clickLevel);

        ++tick;
        ++mScans;
        int64_t took = (NowNs() - start) / 1000;
        if (took > mWorstScanUs) mWorstScanUs = took;

        if (mExternalTrigger.load(std::memory_order_relaxed)) {
            // One scan per trigger (e.g. from the audio clock). The timeout
            // only lets mStop and a switch back to the timer be seen.
            std::unique_lock<std::mutex> lock(mTriggerMutex);
            mTriggerCv.wait_for(lock, std::chrono::milliseconds(50), [&] {
                return mTriggers > 0 || mStop || !mExternalTrigger.load(std::memory_order_relaxed);
            });
            if (mTriggers > 0) --mTriggers;
            next = NowNs();
            continue;
        }
        int64_t step = periodUs * 1000LL;
        const double jitter = mScanJitter.load(std::memory_order_relaxed);
        if (jitter > 0) {
            mRng ^= mRng << 13; mRng ^= mRng >> 7; mRng ^= mRng << 17;  // xorshift64
            double u = (mRng >> 11) * (1.0 / 9007199254740992.0);      // [0, 1)
            step += static_cast<int64_t>(step * jitter * (2.0 * u - 1.0));
        }
        next += step;  // absolute deadline: the mean rate stays periodUs
        int64_t now = NowNs();
        if (next < now - 10LL * periodUs * 1000LL) next = now;  // fell behind, don't burst
        timespec ts;
        ts.tv_sec = next / 1000000000LL;
        ts.tv_nsec = next % 1000000000LL;
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
    }
}

// Gate levels in kGates order: from the fast read's register word (no extra
// read), else from the edge request with its edge detection off, else (no
// edge events at all) from the polled request.
bool Inputs::ReadGates(const uint32_t *aGpioWord, const std::vector<unsigned> &aPolledPins,
                       const std::vector<int> &aLevels, int aOut[]) {
    if (aGpioWord) {
        for (size_t g = 0; g < kGates.size(); ++g) aOut[g] = (*aGpioWord >> kGates[g]) & 1;
        return true;
    }
    if (!mGatesPolled) {
        std::vector<int> v;
        if (!mEdges.GetAll(v) || v.size() != kGates.size()) return false;
        for (size_t g = 0; g < kGates.size(); ++g) aOut[g] = v[g];
        return true;
    }
    if (aLevels.size() != aPolledPins.size()) return false;
    for (size_t g = 0; g < kGates.size(); ++g) {
        aOut[g] = -1;
        for (size_t i = 0; i < aPolledPins.size(); ++i)
            if (aPolledPins[i] == kGates[g]) aOut[g] = aLevels[i];
        if (aOut[g] < 0) return false;
    }
    return true;
}

int Inputs::SetGateInterrupts(bool aOn) {
    std::lock_guard<std::mutex> sw(mGateSwitchMutex);
    if (mGatesPolled) {
        if (!aOn) return 0;
        LogError("gate interrupts: no edge events on this system, the gates stay polled");
        return -1;
    }
    if (aOn == mGateIrq.load()) return 0;
    if (!mRunning) {
        mGateIrq = aOn;  // init() applies it
        return 0;
    }
    if (aOn) {
        if (!mEdges.SetEdgeDetection(true)) return -1;
        mGateIrq = true;
    } else {
        {
            std::lock_guard<std::mutex> lock(mMutex);
            for (size_t g = 0; g < kGates.size(); ++g) {
                mGateHold[g].stable = mPinBits[PinSlot(static_cast<int>(kGates[g]))].current;
                mGateHold[g].untilNs = 0;
            }
        }
        mGateIrq = false;
        if (!mEdges.SetEdgeDetection(false)) {
            mGateIrq = true;
            return -1;
        }
    }
    LogInfo("gates: %s", aOn ? "interrupts (edge events)"
                            : "polled every scan, Schmitt trigger hold-off");
    return 0;
}

void Inputs::SetGateHoldoffUs(int aUs) {
    if (aUs < 0) aUs = 0;
    if (aUs > 100000) aUs = 100000;
    mGateHoldoffUs = aUs;
    LogInfo("gate hold-off %d us", aUs);
}

void Inputs::SetScanJitter(double aFraction) {
    if (!(aFraction > 0)) aFraction = 0;  // also NaN
    if (aFraction > 0.9) aFraction = 0.9;
    mScanJitter = aFraction;
}

void Inputs::SetScanTrigger(bool aExternal) {
    mExternalTrigger = aExternal;
    mTriggerCv.notify_all();
}

void Inputs::ScanTrigger() {
    {
        std::lock_guard<std::mutex> lock(mTriggerMutex);
        if (mTriggers < 4) ++mTriggers;  // a late scan catches up, no long burst
    }
    mTriggerCv.notify_all();
}

void Inputs::RunEdges() {
    std::vector<GpioLines::Edge> events;
    while (!mStop) {
        int n = mEdges.WaitEdges(100000000LL, events);  // 100 ms, to notice mStop
        if (n < 0) {
            LogError("gate edge events failed, gates stop updating");
            return;
        }
        if (n == 0) continue;
        std::lock_guard<std::mutex> lock(mMutex);
        for (const GpioLines::Edge &e : events) {
            int s = PinSlot(static_cast<int>(e.pin));
            if (s >= 0) mPinBits[s].Transition(e.level);
        }
    }
}

long long Inputs::Snapshot() {
    if (!mRunning) return -1;
    std::unique_lock<std::mutex> lock(mMutex);
    mAdcCv.wait_for(lock, std::chrono::milliseconds(10),
                    [&] { return mAdcGen != mSnapAdcGen || mStop; });
    int sr = 0;
    for (int i = 0; i < 8; ++i) sr |= mSrBits[i].Consume() << i;
    mSnapSr = sr;
    for (int s = 0; s < mSlotCount; ++s) mSnapPin[s] = mPinBits[s].Consume();
    std::memcpy(mSnapAdc, mAdcLive, sizeof(mSnapAdc));
    mSnapAdcGen = mAdcGen;
    ++mSnapshots;
    return ++mSnapCount;
}

int Inputs::SrBits() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mSnapSr;
}

int Inputs::GpioLevel(int aPin) const {
    std::lock_guard<std::mutex> lock(mMutex);
    int s = PinSlot(aPin);
    return s < 0 ? -1 : mSnapPin[s];
}

int Inputs::AdcCode(int aDevice, int aChannel) const {
    if (aDevice < 0 || aDevice > 1 || aChannel < 0 || aChannel > 7) return 0;
    std::lock_guard<std::mutex> lock(mMutex);
    return mSnapAdc[aDevice][aChannel];
}

int Inputs::AdcCodes(int *aOut, int aN) const {
    if (!aOut || aN <= 0) return 0;
    if (aN > 16) aN = 16;
    std::lock_guard<std::mutex> lock(mMutex);
    for (int i = 0; i < aN; ++i) aOut[i] = mSnapAdc[i / 8][i % 8];
    return aN;
}

int Inputs::GpioLevels(int *aOut, int aN) const {
    if (!aOut || aN <= 0) return 0;
    if (aN > 64) aN = 64;
    std::lock_guard<std::mutex> lock(mMutex);
    for (int pin = 0; pin < aN; ++pin) {
        int s = PinSlot(pin);
        aOut[pin] = s < 0 ? -1 : mSnapPin[s];
    }
    return aN;
}

int Inputs::EncoderId(int aPinA, int aPinB) const {
    if (aPinA == 17 && aPinB == 27) return 0;  // pitch
    if (aPinA == 6 && aPinB == 13) return 1;   // speed
    return -1;
}

int Inputs::EncoderSteps(int aId) {
    if (aId < 0 || aId > 1) return 0;
    if (mRaw[aId].on) return 0;  // the input thread sends them to the engine
    return mEnc[aId].steps.exchange(0);
}

bool Inputs::ClickPressed(int aId) const {
    std::lock_guard<std::mutex> lock(mMutex);
    int s = PinSlot(static_cast<int>(kEncClick[aId]));
    return s >= 0 && mPinDebounce[s].stable == 0;  // pulled up, pressed = 0
}

bool Inputs::SetTargetEncoder(const std::string &aTarget, int aId, EncoderMode aMode) {
    if (aId < 0 || aId > 1) return false;
    std::lock_guard<std::mutex> lock(mRawMutex);
    // A press this target got keeps its release when it stops taking clicks.
    if (mRaw[aId].pressed && aMode == EncoderMode::kOff)
        TheTargets().SendOwnInt(aTarget, std::string("enc/") + kEncName[aId] + "/click", 0);
    if (!TheTargets().SetEncoder(aTarget, aId, aMode)) return false;
    ApplyRaw(aId);
    return true;
}

void Inputs::TargetEncodersChanged() {
    std::lock_guard<std::mutex> lock(mRawMutex);
    for (int id = 0; id < 2; ++id) ApplyRaw(id);
}

// mRawMutex held: raw while any target takes it.
void Inputs::ApplyRaw(int aId) {
    RawState &r = mRaw[aId];
    EncoderMode mode = TheTargets().Encoder(aId);
    bool on = mode == EncoderMode::kRaw;
    bool click = mode == EncoderMode::kClick;
    bool clickBefore = r.SendsClick();
    if (r.on != on) {
        mEnc[aId].steps.exchange(0);  // steps from before the switch belong to nobody
        r.lastDir = 0;
        LogInfo("encoder %s: %s", aId == 0 ? "pitch" : "speed",
                on ? "raw (engine)" : "hybrid (Nebulae)");
    }
    r.on = on;
    r.click = click;
    if (clickBefore != r.SendsClick()) RouteChanged(aId, clickBefore);
}

void Inputs::SendRaw(int aId, bool aClick, int aValue) {
    TheTargets().SendEncoder(aId, aClick, aValue);
}

// mRawMutex held. Click routing started: a click held now is skipped until it
// is released. Stopped: a press already sent gets its release.
void Inputs::RouteChanged(int aId, bool aClickBefore) {
    RawState &r = mRaw[aId];
    bool clickNow = r.SendsClick();
    if (!aClickBefore && clickNow) {
        r.pressed = false;
        r.waitRelease = ClickPressed(aId);
    } else if (aClickBefore && !clickNow && r.pressed) {
        SendRaw(aId, true, 0);
        r.pressed = false;
    }
    mAnyRaw = mRaw[0].SendsClick() || mRaw[1].SendsClick();
}

bool Inputs::EncoderRaw(int aId) const {
    if (aId < 0 || aId > 1) return false;
    return mRaw[aId].on;
}

// Input thread, every scan while an encoder's steps or click go to the engine.
void Inputs::SendRawEncoders(const int aClickLevel[2]) {
    std::lock_guard<std::mutex> lock(mRawMutex);
    for (int id = 0; id < 2; ++id) {
        RawState &r = mRaw[id];
        if (!r.SendsClick()) continue;
        if (r.on) {
            // The first steps after a direction change are dropped: a glitch
            // step backwards never reaches the engine.
            int steps = mEnc[id].steps.exchange(0);
            if (steps != 0) {
                int dir = steps > 0 ? 1 : -1;
                if (dir == r.lastDir) SendRaw(id, false, steps);
                r.lastDir = dir;
            }
        }
        if (aClickLevel[id] < 0) continue;
        bool pressed = aClickLevel[id] == 0;
        if (r.waitRelease) {
            if (!pressed) r.waitRelease = false;
        } else if (pressed != r.pressed) {
            r.pressed = pressed;
            SendRaw(id, true, pressed ? 1 : 0);
        }
    }
}

void Inputs::SetEol(int aHigh) { mEolOut.Set(kEolPin, aHigh ? 1 : 0); }

void Inputs::Stats(char *aBuf, size_t aLen) {
    int64_t now = NowNs();
    double secs = (now - mLastStatNs) / 1e9;
    uint64_t scans = mScans, snaps = mSnapshots;
    if (secs <= 0) secs = 1;
    std::snprintf(aBuf, aLen, "scan %.0f Hz, snapshot %.0f Hz, worst scan %lld us, gpio %s, gates %s",
                  (scans - mLastStatScans) / secs, (snaps - mLastStatSnaps) / secs,
                  static_cast<long long>(mWorstScanUs.exchange(0)),
                  FastGpio() ? "fast" : "libgpiod", GateInterrupts() ? "interrupts" : "polled");
    mLastStatScans = scans;
    mLastStatSnaps = snaps;
    mLastStatNs = now;
}

}  // namespace nebio
