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

// BCM pin numbers, same as the Python modules.
constexpr unsigned kSrData = 5;    // shiftregister.py
constexpr unsigned kSrLatch = 15;
constexpr unsigned kSrClock = 14;
constexpr unsigned kEolPin = 16;   // control.py EOL_OUT_PIN
constexpr unsigned kClickPitch = 22;  // ui.py
constexpr unsigned kClickSpeed = 26;
// Per encoder id (0 = pitch, 1 = speed).
constexpr unsigned kEncClick[2] = {kClickPitch, kClickSpeed};
constexpr const char *kEncName[2] = {"pitch", "speed"};
const std::vector<unsigned> kGates = {4, 25, 23, 24};  // freeze, reset, next, record
// NOTE: GPIO 7/8 (POT/CV select in control.py) are the SPI chip selects and
// are owned by the spidev driver, so they are deliberately not touched here.

constexpr int kMinScanHz = 100;
constexpr int kMaxScanHz = 2000;
constexpr int kButtonDebounceUs = 8000;  // buttons/clicks, kept at 8 ms for any scan rate
constexpr int kSrGateBit = 6;        // source gate arrives through the shift register
constexpr uint32_t kSpiHz = 1000000;  // MCP3208.py
// POT channels 3 and 4 have no knob: not read.
constexpr uint8_t kPotChannels = 0b11100111;

// The CD4021 needs a few hundred ns per latch/clock level at 3.3 V.
constexpr int64_t kFastPulseNs = 1000;
// Self-check before switching to fast GPIO: reads compared both ways.
constexpr int kFastCheckRounds = 50;
constexpr int kFastCheckMaxMismatch = 5;  // inputs may change between the two reads

int64_t nowNs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

bool isGate(unsigned pin) {
    for (unsigned g : kGates)
        if (g == pin) return true;
    return false;
}

int seqDirection(int a, int b, int c) {
    static const int fwd[4][3] = {{0, 1, 3}, {1, 3, 2}, {3, 2, 0}, {2, 0, 1}};
    static const int rev[4][3] = {{0, 2, 3}, {2, 3, 1}, {3, 1, 0}, {1, 0, 2}};
    for (int i = 0; i < 4; ++i) {
        if (fwd[i][0] == a && fwd[i][1] == b && fwd[i][2] == c) return 1;
        if (rev[i][0] == a && rev[i][1] == b && rev[i][2] == c) return -1;
    }
    return 0;
}

}  // namespace

int Debounce::feed(int v) {
    if (v == raw) {
        if (count < need) ++count;
    } else {
        raw = v;
        count = 0;
    }
    if (count >= need) stable = raw;
    return stable;
}

int GateHoldoff::feed(int v, int64_t nowNs, int64_t holdNs) {
    if (nowNs >= untilNs && v != stable) {
        stable = v;
        untilNs = nowNs + holdNs;
    }
    return stable;
}

void StretchBit::reset(int v) {
    current = reported = v;
    pending = 0;
}

void StretchBit::transition(int v) {
    if (v == current) return;
    current = v;
    ++pending;
    if (pending > 2) pending -= 2;  // drop a whole pulse, keep the parity
}

int StretchBit::consume() {
    if (pending > 0) {
        reported ^= 1;
        --pending;
    } else {
        reported = current;
    }
    return reported;
}

void Encoder::reset(int state) {
    hist[0] = state;
    histLen = 1;
}

void Encoder::update(int state) {
    if (hist[histLen - 1] == state) return;
    hist[histLen++] = state;
    if (histLen != 3) return;
    steps += seqDirection(hist[0], hist[1], hist[2]);
    hist[0] = hist[1];
    hist[1] = hist[2];
    histLen = 2;
}

Inputs &Inputs::instance() {
    static Inputs *inputs = new Inputs();  // never destroyed, see GpioChip
    return *inputs;
}

int Inputs::setRates(int scanHz, int digitalHz, int adcHz) {
    if (scanHz < kMinScanHz || scanHz > kMaxScanHz || digitalHz < 1 || digitalHz > scanHz ||
        adcHz < 1 || adcHz > scanHz) {
        logError("invalid input rates: scan %d Hz (allowed %d-%d), digital %d Hz and adc %d Hz "
                 "(allowed 1-scan)", scanHz, kMinScanHz, kMaxScanHz, digitalHz, adcHz);
        return -1;
    }
    int periodUs = 1000000 / scanHz;
    // Digital inputs and ADC run every nth scan, rounded.
    int digitalNth = (scanHz + digitalHz / 2) / digitalHz;
    int adcNth = (scanHz + adcHz / 2) / adcHz;
    if (digitalNth < 1) digitalNth = 1;
    if (adcNth < 1) adcNth = 1;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        scanPeriodUs_.store(periodUs, std::memory_order_relaxed);
        digitalEveryNth_.store(digitalNth, std::memory_order_relaxed);
        adcEveryNth_.store(adcNth, std::memory_order_relaxed);
        applyDebounce(periodUs, digitalNth);
    }
    logInfo("input rates: scan (encoders) %d Hz, digital %d Hz, adc %d Hz", this->scanHz(),
            this->digitalHz(), this->adcHz());
    return 0;
}

int Inputs::scanHz() const { return 1000000 / scanPeriodUs_.load(std::memory_order_relaxed); }

int Inputs::digitalHz() const {
    return 1000000 / scanPeriodUs_.load(std::memory_order_relaxed) /
           digitalEveryNth_.load(std::memory_order_relaxed);
}

int Inputs::adcHz() const {
    return 1000000 / scanPeriodUs_.load(std::memory_order_relaxed) /
           adcEveryNth_.load(std::memory_order_relaxed);
}

// Debounce counts are in digital reads; keep the button debounce time at
// kButtonDebounceUs whatever the rates are. Caller holds mutex_.
void Inputs::applyDebounce(int scanPeriodUs, int digitalNth) {
    const int readUs = scanPeriodUs * digitalNth;
    int need = (kButtonDebounceUs + readUs / 2) / readUs;
    if (need < 1) need = 1;
    for (int i = 0; i < 8; ++i) srDebounce_[i].need = i == kSrGateBit ? 0 : need;
    for (int s = 0; s < slotCount_; ++s)
        if (pinDebounce_[s].need > 0) pinDebounce_[s].need = need;
}

int Inputs::pinSlot(int pin) const {
    if (pin < 0 || pin >= 64) return -1;
    return slotOfPin_[pin];
}

int Inputs::init() {
    if (running_) return 0;
    if (!GpioChip::instance().get()) return -1;

    for (int &s : slotOfPin_) s = -1;
    slotCount_ = 0;

    srOut_.requestOutputs({kSrLatch, kSrClock}, 0);
    srIn_.requestInputs({kSrData}, Bias::Off, false);
    eolOut_.requestOutputs({kEolPin}, 0);

    gatesPolled_ = !edges_.requestInputs(kGates, Bias::PullUp, true);
    std::vector<unsigned> polledPins = {kClickPitch, kClickSpeed};
    // state = level(27) | level(17) << 1 and level(13) | level(6) << 1.
    enc_[0].pinA = 27;
    enc_[0].pinB = 17;
    enc_[1].pinA = 13;
    enc_[1].pinB = 6;
    for (const Encoder &e : enc_) {
        polledPins.push_back(e.pinA);
        polledPins.push_back(e.pinB);
    }
    if (gatesPolled_) {
        logInfo("edge events not available, polling the gate inputs instead");
        polledPins.insert(polledPins.end(), kGates.begin(), kGates.end());
    }
    polled_.requestInputs(polledPins, Bias::PullUp, false);

    adc_[0].open("/dev/spidev0.0", kSpiHz);
    adc_[1].open("/dev/spidev0.1", kSpiHz);
    adc_[1].setChannelMask(kPotChannels);

    // Slots for the pins Python reads through switch.py.
    auto addSlot = [&](unsigned pin, int debounce) {
        int s = slotCount_++;
        slotOfPin_[pin] = s;
        slotPin_[s] = static_cast<int>(pin);
        pinDebounce_[s] = Debounce();
        pinDebounce_[s].need = debounce;
    };
    addSlot(kClickPitch, 1);  // debounced; applyDebounce() sets the scan count
    addSlot(kClickSpeed, 1);
    for (unsigned g : kGates) addSlot(g, 0);  // gates: no debounce
    for (int i = 0; i < 8; ++i) srDebounce_[i] = Debounce();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        applyDebounce(scanPeriodUs_.load(std::memory_order_relaxed),
                      digitalEveryNth_.load(std::memory_order_relaxed));
    }

    // Real levels: a button held at boot is seen at once.
    for (int s = 0; s < slotCount_; ++s) {
        unsigned pin = static_cast<unsigned>(slotPin_[s]);
        int level = polled_.get(pin);
        if (level < 0) level = edges_.get(pin);
        if (level < 0) level = 1;  // pulled up = released
        pinDebounce_[s].raw = pinDebounce_[s].stable = level;
        pinDebounce_[s].count = pinDebounce_[s].need;
        pinBits_[s].reset(level);
        snapPin_[s] = level;
    }
    for (size_t g = 0; g < kGates.size(); ++g) {
        gateHold_[g].stable = snapPin_[pinSlot(static_cast<int>(kGates[g]))];
        gateHold_[g].untilNs = 0;
    }
    if (!gatesPolled_ && !gateIrq_ && !edges_.setEdgeDetection(false)) gateIrq_ = true;
    // Shift register starts at 0 and needs a stable read.
    for (int i = 0; i < 8; ++i) srBits_[i].reset(0);
    snapSr_ = 0;

    for (Encoder &e : enc_) {
        int a = polled_.get(e.pinA), b = polled_.get(e.pinB);
        e.reset((a > 0 ? 1 : 0) | ((b > 0 ? 1 : 0) << 1));
        e.steps = 0;
    }

    stop_ = false;
    running_ = true;
    lastStatNs_ = nowNs();
    thread_ = std::thread(&Inputs::run, this);
    if (!gatesPolled_) edgeThread_ = std::thread(&Inputs::runEdges, this);
    logInfo("inputs running (sr=%d clicks/enc=%d gates=%s adc cv=%d pot=%d)", srIn_.ok(),
            polled_.ok(), gateInterrupts() ? "events" : "polled", adc_[0].ok(), adc_[1].ok());
    return 0;
}

void Inputs::shutdown() {
    if (!running_) return;
    stop_ = true;
    adcCv_.notify_all();
    if (thread_.joinable()) thread_.join();
    if (edgeThread_.joinable()) edgeThread_.join();
    srOut_.release();
    srIn_.release();
    polled_.release();
    edges_.release();
    eolOut_.release();
    adc_[0].close();
    adc_[1].close();
    running_ = false;
}

bool Inputs::readShiftRegister(uint8_t &bits) {
    if (!srOut_.ok() || !srIn_.ok()) return false;
    // Pulse latch, then clock out 8 bits.
    srOut_.set(kSrLatch, 1);
    srOut_.set(kSrLatch, 0);
    bits = 0;
    for (int i = 0; i < 8; ++i) {
        srOut_.set(kSrClock, 0);
        if (srIn_.get(kSrData) == 1) bits |= static_cast<uint8_t>(1 << i);
        srOut_.set(kSrClock, 1);
    }
    return true;
}

namespace {

// Busy-waits at least ns (vDSO clock, no syscall).
void spinNs(int64_t ns) {
    int64_t end = nowNs() + ns;
    while (nowNs() < end) {
    }
}

}  // namespace

// Same sequence as readShiftRegister(), through /dev/gpiomem, every level held
// for at least kFastPulseNs.
bool Inputs::readShiftRegisterFast(uint8_t &bits) {
    GpioMem &m = GpioMem::instance();
    const uint32_t latch = 1u << kSrLatch, clock = 1u << kSrClock, data = 1u << kSrData;
    m.write(latch, 0);
    spinNs(kFastPulseNs);
    m.write(0, latch);
    spinNs(kFastPulseNs);
    bits = 0;
    for (int i = 0; i < 8; ++i) {
        m.write(0, clock);
        spinNs(kFastPulseNs);
        if (m.levels() & data) bits |= static_cast<uint8_t>(1 << i);
        m.write(clock, 0);
        spinNs(kFastPulseNs);
    }
    return true;
}

// Returns the whole level register (GPIO 0-31), the gates are in it too.
uint32_t Inputs::readPolledFast(const std::vector<unsigned> &pins, std::vector<int> &levels) {
    uint32_t lev = GpioMem::instance().levels();
    levels.resize(pins.size());
    for (size_t i = 0; i < pins.size(); ++i) levels[i] = (lev >> pins[i]) & 1;
    return lev;
}

// Runs in the input thread (so nothing else clocks the shift register).
bool Inputs::fastSelfCheck() {
    const std::vector<unsigned> &pins = polled_.pins();
    std::vector<int> slow, fast;
    int srMismatch = 0, pinMismatch = 0;
    for (int r = 0; r < kFastCheckRounds; ++r) {
        uint8_t a = 0, b = 0;
        if (!readShiftRegister(a) || !readShiftRegisterFast(b)) return false;
        if (a != b) ++srMismatch;
        if (!polled_.getAll(slow)) return false;
        readPolledFast(pins, fast);
        if (slow != fast) ++pinMismatch;
    }
    if (srMismatch > kFastCheckMaxMismatch || pinMismatch > kFastCheckMaxMismatch) {
        logError("fast GPIO self-check failed (%d/%d shift register and %d/%d pin reads differ), "
                 "staying on libgpiod", srMismatch, kFastCheckRounds, pinMismatch, kFastCheckRounds);
        return false;
    }
    logInfo("fast GPIO self-check ok (%d/%d and %d/%d reads differ)", srMismatch, kFastCheckRounds,
            pinMismatch, kFastCheckRounds);
    return true;
}

int Inputs::setFastGpio(bool on) {
    if (!on) {
        fastGpio_.store(false, std::memory_order_relaxed);
        logInfo("fast GPIO off (libgpiod)");
        return 0;
    }
    if (!running_ || !srOut_.ok() || !srIn_.ok() || !polled_.ok()) {
        logError("fast GPIO: inputs not running");
        return -1;
    }
    GpioMem &m = GpioMem::instance();
    if (!m.open()) return -1;
    // Only switch if the pins are set up the way libgpiod requested them:
    // latch/clock outputs, data and polled pins inputs. Read only.
    if (m.function(kSrLatch) != 1 || m.function(kSrClock) != 1 || m.function(kSrData) != 0) {
        logError("fast GPIO: unexpected pin functions (latch %d, clock %d, data %d)",
                 m.function(kSrLatch), m.function(kSrClock), m.function(kSrData));
        return -1;
    }
    for (unsigned p : polled_.pins()) {
        if (p > 31 || m.function(p) != 0) {
            logError("fast GPIO: pin %u is not an input (function %d)", p, m.function(p));
            return -1;
        }
    }
    m.setWritable((1u << kSrLatch) | (1u << kSrClock));
    // The input thread runs the self-check at the start of its next scan.
    fastResult_.store(0);
    fastRequest_.store(true);
    for (int i = 0; i < 200 && fastRequest_.load(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (fastRequest_.load()) {
        fastRequest_.store(false);
        logError("fast GPIO: self-check did not run");
        return -1;
    }
    return fastResult_.load() == 1 ? 0 : -1;
}

void Inputs::run() {
    std::vector<int> levels;
    const std::vector<unsigned> &polledPins = polled_.pins();
    uint64_t tick = 0;
    int64_t next = nowNs();
    while (!stop_) {
        int64_t start = nowNs();

        // Relaxed: one scan with mixed old/new rates is harmless.
        const int periodUs = scanPeriodUs_.load(std::memory_order_relaxed);
        const int digitalNth = digitalEveryNth_.load(std::memory_order_relaxed);
        const int adcNth = adcEveryNth_.load(std::memory_order_relaxed);
        bool digitalScan = (tick % static_cast<uint64_t>(digitalNth)) == 0;
        bool adcScan = (tick % static_cast<uint64_t>(adcNth)) == 0;

        if (fastRequest_.load(std::memory_order_relaxed)) {  // from setFastGpio(true)
            bool ok = fastSelfCheck();
            fastGpio_.store(ok, std::memory_order_relaxed);
            fastResult_.store(ok ? 1 : -1);
            fastRequest_.store(false);
            if (ok) logInfo("fast GPIO on (/dev/gpiomem, %s)", GpioMem::instance().board().c_str());
        }
        const bool fast = fastGpio_.load(std::memory_order_relaxed);

        uint8_t sr = 0;
        bool srOk = digitalScan && (fast ? readShiftRegisterFast(sr) : readShiftRegister(sr));
        // One read for all polled pins (encoders and clicks share the request).
        bool polledOk = true;
        uint32_t gpioWord = 0;  // all GPIO 0-31, fast mode only
        if (fast)
            gpioWord = readPolledFast(polledPins, levels);
        else
            polledOk = polled_.getAll(levels);
        uint16_t codes[2][8] = {};  // channels not read (see kPotChannels) stay 0
        int clickLevel[2] = {-1, -1};  // debounced click levels, -1 = not read this scan
        bool adcOk[2] = {false, false};
        if (adcScan) {
            adcOk[0] = adc_[0].readAll(codes[0]);
            adcOk[1] = adc_[1].readAll(codes[1]);
        }
        // Polled gates are read on every scan, not only the digital ones:
        // a short trigger is missed only when shorter than one scan.
        int gateLevel[4];
        const bool gatesRead = !gateInterrupts() &&
                               readGates(fast ? &gpioWord : nullptr, polledPins, levels, gateLevel);
        const int64_t holdNs = gateHoldoffUs_.load(std::memory_order_relaxed) * 1000LL;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (srOk) {
                for (int i = 0; i < 8; ++i) srBits_[i].transition(srDebounce_[i].feed((sr >> i) & 1));
            }
            if (gatesRead) {
                for (size_t g = 0; g < kGates.size(); ++g) {
                    int s = pinSlot(static_cast<int>(kGates[g]));
                    pinBits_[s].transition(gateHold_[g].feed(gateLevel[g], start, holdNs));
                }
            }
            if (polledOk && digitalScan) {
                for (size_t i = 0; i < polledPins.size(); ++i) {
                    int s = pinSlot(static_cast<int>(polledPins[i]));
                    if (s >= 0 && !isGate(polledPins[i]))  // gates: above
                        pinBits_[s].transition(pinDebounce_[s].feed(levels[i]));
                }
                for (int id = 0; id < 2; ++id) {
                    int s = pinSlot(static_cast<int>(kEncClick[id]));
                    if (s >= 0) clickLevel[id] = pinDebounce_[s].stable;
                }
            }
            if (adcScan) {
                for (int d = 0; d < 2; ++d) {
                    if (adcOk[d]) std::memcpy(adcLive_[d], codes[d], sizeof(codes[d]));
                }
                ++adcGen_;
            }
        }
        if (adcScan) adcCv_.notify_all();

        if (polledOk) {
            for (Encoder &e : enc_) {
                int a = 0, b = 0;
                for (size_t i = 0; i < polledPins.size(); ++i) {
                    if (polledPins[i] == e.pinA) a = levels[i];
                    if (polledPins[i] == e.pinB) b = levels[i];
                }
                e.update(a | (b << 1));
            }
        }
        if (anyRaw_.load(std::memory_order_relaxed)) sendRawEncoders(clickLevel);

        ++tick;
        ++scans_;
        int64_t took = (nowNs() - start) / 1000;
        if (took > worstScanUs_) worstScanUs_ = took;

        if (externalTrigger_.load(std::memory_order_relaxed)) {
            // One scan per trigger (e.g. from the audio clock). The timeout
            // only lets stop_ and a switch back to the timer be seen.
            std::unique_lock<std::mutex> lock(triggerMutex_);
            triggerCv_.wait_for(lock, std::chrono::milliseconds(50), [&] {
                return triggers_ > 0 || stop_ || !externalTrigger_.load(std::memory_order_relaxed);
            });
            if (triggers_ > 0) --triggers_;
            next = nowNs();
            continue;
        }
        int64_t step = periodUs * 1000LL;
        const double jitter = scanJitter_.load(std::memory_order_relaxed);
        if (jitter > 0) {
            rng_ ^= rng_ << 13; rng_ ^= rng_ >> 7; rng_ ^= rng_ << 17;  // xorshift64
            double u = (rng_ >> 11) * (1.0 / 9007199254740992.0);      // [0, 1)
            step += static_cast<int64_t>(step * jitter * (2.0 * u - 1.0));
        }
        next += step;  // absolute deadline: the mean rate stays periodUs
        int64_t now = nowNs();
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
bool Inputs::readGates(const uint32_t *gpioWord, const std::vector<unsigned> &polledPins,
                       const std::vector<int> &levels, int out[]) {
    if (gpioWord) {
        for (size_t g = 0; g < kGates.size(); ++g) out[g] = (*gpioWord >> kGates[g]) & 1;
        return true;
    }
    if (!gatesPolled_) {
        std::vector<int> v;
        if (!edges_.getAll(v) || v.size() != kGates.size()) return false;
        for (size_t g = 0; g < kGates.size(); ++g) out[g] = v[g];
        return true;
    }
    if (levels.size() != polledPins.size()) return false;
    for (size_t g = 0; g < kGates.size(); ++g) {
        out[g] = -1;
        for (size_t i = 0; i < polledPins.size(); ++i)
            if (polledPins[i] == kGates[g]) out[g] = levels[i];
        if (out[g] < 0) return false;
    }
    return true;
}

int Inputs::setGateInterrupts(bool on) {
    std::lock_guard<std::mutex> sw(gateSwitchMutex_);
    if (gatesPolled_) {
        if (!on) return 0;
        logError("gate interrupts: no edge events on this system, the gates stay polled");
        return -1;
    }
    if (on == gateIrq_.load()) return 0;
    if (!running_) {
        gateIrq_ = on;  // init() applies it
        return 0;
    }
    if (on) {
        if (!edges_.setEdgeDetection(true)) return -1;
        gateIrq_ = true;
    } else {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (size_t g = 0; g < kGates.size(); ++g) {
                gateHold_[g].stable = pinBits_[pinSlot(static_cast<int>(kGates[g]))].current;
                gateHold_[g].untilNs = 0;
            }
        }
        gateIrq_ = false;
        if (!edges_.setEdgeDetection(false)) {
            gateIrq_ = true;
            return -1;
        }
    }
    logInfo("gates: %s", on ? "interrupts (edge events)"
                            : "polled every scan, Schmitt trigger hold-off");
    return 0;
}

void Inputs::setGateHoldoffUs(int us) {
    if (us < 0) us = 0;
    if (us > 100000) us = 100000;
    gateHoldoffUs_ = us;
    logInfo("gate hold-off %d us", us);
}

void Inputs::setScanJitter(double fraction) {
    if (!(fraction > 0)) fraction = 0;  // also NaN
    if (fraction > 0.9) fraction = 0.9;
    scanJitter_ = fraction;
}

void Inputs::setScanTrigger(bool external) {
    externalTrigger_ = external;
    triggerCv_.notify_all();
}

void Inputs::scanTrigger() {
    {
        std::lock_guard<std::mutex> lock(triggerMutex_);
        if (triggers_ < 4) ++triggers_;  // a late scan catches up, no long burst
    }
    triggerCv_.notify_all();
}

void Inputs::runEdges() {
    std::vector<GpioLines::Edge> events;
    while (!stop_) {
        int n = edges_.waitEdges(100000000LL, events);  // 100 ms, to notice stop_
        if (n < 0) {
            logError("gate edge events failed, gates stop updating");
            return;
        }
        if (n == 0) continue;
        std::lock_guard<std::mutex> lock(mutex_);
        for (const GpioLines::Edge &e : events) {
            int s = pinSlot(static_cast<int>(e.pin));
            if (s >= 0) pinBits_[s].transition(e.level);
        }
    }
}

long long Inputs::snapshot() {
    if (!running_) return -1;
    std::unique_lock<std::mutex> lock(mutex_);
    adcCv_.wait_for(lock, std::chrono::milliseconds(10),
                    [&] { return adcGen_ != snapAdcGen_ || stop_; });
    int sr = 0;
    for (int i = 0; i < 8; ++i) sr |= srBits_[i].consume() << i;
    snapSr_ = sr;
    for (int s = 0; s < slotCount_; ++s) snapPin_[s] = pinBits_[s].consume();
    std::memcpy(snapAdc_, adcLive_, sizeof(snapAdc_));
    snapAdcGen_ = adcGen_;
    ++snapshots_;
    return ++snapCount_;
}

int Inputs::srBits() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snapSr_;
}

int Inputs::gpioLevel(int pin) const {
    std::lock_guard<std::mutex> lock(mutex_);
    int s = pinSlot(pin);
    return s < 0 ? -1 : snapPin_[s];
}

int Inputs::adcCode(int device, int channel) const {
    if (device < 0 || device > 1 || channel < 0 || channel > 7) return 0;
    std::lock_guard<std::mutex> lock(mutex_);
    return snapAdc_[device][channel];
}

int Inputs::adcCodes(int *out, int n) const {
    if (!out || n <= 0) return 0;
    if (n > 16) n = 16;
    std::lock_guard<std::mutex> lock(mutex_);
    for (int i = 0; i < n; ++i) out[i] = snapAdc_[i / 8][i % 8];
    return n;
}

int Inputs::gpioLevels(int *out, int n) const {
    if (!out || n <= 0) return 0;
    if (n > 64) n = 64;
    std::lock_guard<std::mutex> lock(mutex_);
    for (int pin = 0; pin < n; ++pin) {
        int s = pinSlot(pin);
        out[pin] = s < 0 ? -1 : snapPin_[s];
    }
    return n;
}

int Inputs::encoderId(int pinA, int pinB) const {
    if (pinA == 17 && pinB == 27) return 0;  // pitch, ui.py
    if (pinA == 6 && pinB == 13) return 1;   // speed, ui.py
    return -1;
}

int Inputs::encoderSteps(int id) {
    if (id < 0 || id > 1) return 0;
    if (raw_[id].on) return 0;  // the input thread sends them to the engine
    return enc_[id].steps.exchange(0);
}

bool Inputs::clickPressed(int id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    int s = pinSlot(static_cast<int>(kEncClick[id]));
    return s >= 0 && pinDebounce_[s].stable == 0;  // pulled up, pressed = 0
}

void Inputs::setEncoderRaw(int id, bool on) {
    if (id < 0 || id > 1) return;
    std::lock_guard<std::mutex> lock(rawMutex_);
    RawState &r = raw_[id];
    if (r.on == on) return;
    enc_[id].steps.exchange(0);  // steps from before the switch belong to nobody
    r.lastDir = 0;
    bool clickBefore = r.sendsClick();
    r.on = on;
    routeChanged(id, clickBefore);
    logInfo("encoder %s: %s", id == 0 ? "pitch" : "speed",
            on ? "raw (engine)" : "hybrid (Nebulae)");
}

void Inputs::setEncoderClick(int id, bool on) {
    if (id < 0 || id > 1) return;
    std::lock_guard<std::mutex> lock(rawMutex_);
    RawState &r = raw_[id];
    if (r.click == on) return;
    bool clickBefore = r.sendsClick();
    r.click = on;
    routeChanged(id, clickBefore);
}

void Inputs::setEnginePrefix(const std::string &prefix) {
    std::lock_guard<std::mutex> lock(rawMutex_);
    for (int id = 0; id < 2; ++id) {
        raw_[id].stepsPath = prefix + "/enc/" + kEncName[id];
        raw_[id].clickPath = raw_[id].stepsPath + "/click";
    }
}

// rawMutex_ held. Click routing started: a click held now is skipped until it
// is released. Stopped: a press already sent gets its release.
void Inputs::routeChanged(int id, bool clickBefore) {
    RawState &r = raw_[id];
    bool clickNow = r.sendsClick();
    if (!clickBefore && clickNow) {
        r.pressed = false;
        r.waitRelease = clickPressed(id);
    } else if (clickBefore && !clickNow && r.pressed) {
        engine().sendInt(raw_[id].clickPath.c_str(), 0);
        r.pressed = false;
    }
    anyRaw_ = raw_[0].sendsClick() || raw_[1].sendsClick();
}

bool Inputs::encoderRaw(int id) const {
    if (id < 0 || id > 1) return false;
    return raw_[id].on;
}

// Input thread, every scan while an encoder's steps or click go to the engine.
void Inputs::sendRawEncoders(const int clickLevel[2]) {
    std::lock_guard<std::mutex> lock(rawMutex_);
    for (int id = 0; id < 2; ++id) {
        RawState &r = raw_[id];
        if (!r.sendsClick()) continue;
        if (r.on) {
            // The first steps after a direction change are dropped: a glitch
            // step backwards never reaches the engine.
            int steps = enc_[id].steps.exchange(0);
            if (steps != 0) {
                int dir = steps > 0 ? 1 : -1;
                if (dir == r.lastDir) engine().sendInt(r.stepsPath.c_str(), steps);
                r.lastDir = dir;
            }
        }
        if (clickLevel[id] < 0) continue;
        bool pressed = clickLevel[id] == 0;
        if (r.waitRelease) {
            if (!pressed) r.waitRelease = false;
        } else if (pressed != r.pressed) {
            r.pressed = pressed;
            engine().sendInt(raw_[id].clickPath.c_str(), pressed ? 1 : 0);
        }
    }
}

void Inputs::setEol(int high) { eolOut_.set(kEolPin, high ? 1 : 0); }

void Inputs::stats(char *buf, size_t len) {
    int64_t now = nowNs();
    double secs = (now - lastStatNs_) / 1e9;
    uint64_t scans = scans_, snaps = snapshots_;
    if (secs <= 0) secs = 1;
    std::snprintf(buf, len, "scan %.0f Hz, snapshot %.0f Hz, worst scan %lld us, gpio %s, gates %s",
                  (scans - lastStatScans_) / secs, (snaps - lastStatSnaps_) / secs,
                  static_cast<long long>(worstScanUs_.exchange(0)),
                  fastGpio() ? "fast" : "libgpiod", gateInterrupts() ? "interrupts" : "polled");
    lastStatScans_ = scans;
    lastStatSnaps_ = snaps;
    lastStatNs_ = now;
}

}  // namespace nebio
