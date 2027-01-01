// The fakes under Nebulae for the tests: nebio's C functions (every call
// logged as text, unless quiet) and the clock. The scenario runner and
// pitch_tests use them.
#pragma once

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "host/nebio_api.h"
#include "value.h"

namespace neb::fakes {

inline std::string Esc(const std::string &aS) {
    std::string out;
    for (char c : aS) out += c == '\n' ? std::string("\\n") : std::string(1, c);
    return out;
}

// A number as "n:<value>", whatever its C++ or Python type: the trace checks
// values, not types (what goes out is typed by the nebio call, e.g.
// target_send_int or target_send_float). Whole numbers without ".0", no -0.
inline std::string Num(double aX) {
    if (aX == 0.0) return "n:0";
    if (std::isfinite(aX) && aX == std::trunc(aX) && std::fabs(aX) < 1e15)
        return "n:" + std::to_string(static_cast<long long>(aX));
    return "n:" + TraceNumber(aX);
}

inline std::string Fmt(const Value &aV) {
    switch (aV.mType) {
    case Value::None: return "None";
    case Value::Bool: return Num(aV.mB ? 1 : 0);
    case Value::Int:
        return std::llabs(aV.mI) < 1000000000000000LL ? Num(static_cast<double>(aV.mI))
                                                    : "n:" + std::to_string(aV.mI);
    case Value::Float: return Num(aV.mF);
    case Value::Str: return "s:" + Esc(aV.mS);
    case Value::List: {
        std::string out = "[";
        for (size_t k = 0; k < aV.mList.size(); ++k) out += (k ? "," : "") + Fmt(aV.mList[k]);
        return out + "]";
    }
    }
    return "?";
}

inline Value B(bool aB) { return Value::Boolean(aB); }
inline Value S(const std::string &aS) { return Value::Text(aS); }
inline Value L(std::vector<Value> aV) { return Value::Of(std::move(aV)); }

class FakeClock : public Clock {
public:
    double mT = 1000.0;
    double Time() override { return mT; }
    void Sleep(double aS) override { mT += aS; }
};

class FakeNebioC : public NebioC {
public:
    std::vector<std::string> mCalls;
    bool mQuiet = false;  // "calls.quiet 1": no call log (benchmarks)
    int mAdc[16] = {};
    int mGpio[64];
    int mSr = 0;
    long long mSnapN = 0;
    std::map<std::string, Value> mRet;

    FakeNebioC() {
        for (int &g : mGpio) g = -1;
    }
    void Log(const std::string &aName, std::vector<Value> aArgs) {
        if (mQuiet) return;
        std::string s = aName + "(";
        for (size_t k = 0; k < aArgs.size(); ++k) s += (k ? "," : "") + Fmt(aArgs[k]);
        mCalls.push_back(s + ")");
    }
    int R(const std::string &aName) {
        auto it = mRet.find(aName);
        return it == mRet.end() ? 0 : static_cast<int>(ToInt(it->second));
    }
    int Call(const std::string &aName, std::vector<Value> aArgs = {}) {
        Log(aName, std::move(aArgs));
        return R(aName);
    }

    int InputsInit() override { return Call("inputs_init"); }
    std::string LastError() override { return "fake error"; }
    long long Snapshot() override { return ++mSnapN; }
    int SrBits() override { return mSr; }
    int AdcCodes(int *aOut, int aN) override {
        for (int i = 0; i < aN; ++i) aOut[i] = mAdc[i];
        return aN;
    }
    int GpioLevels(int *aOut, int aN) override {
        for (int i = 0; i < aN; ++i) aOut[i] = mGpio[i];
        return aN;
    }
    // "encid": an id per encoder (by its first pin), "turn": its next steps,
    // one per call; else what "ret" gives.
    std::map<int, int> mEncIds;
    std::map<int, std::deque<int>> mTurns;
    int EncoderId(int aA, int aB) override {
        int r = Call("encoder_id", {I(aA), I(aB)});
        auto it = mEncIds.find(aA);
        return it == mEncIds.end() ? r : it->second;
    }
    int EncoderSteps(int aId) override {
        int r = Call("encoder_steps", {I(aId)});
        if (mEncIds.empty()) return r;
        auto &q = mTurns[aId];
        if (q.empty()) return 0;
        r = q.front();
        q.pop_front();
        return r;
    }
    int EncoderRaw(int aId) override { return Call("encoder_raw", {I(aId)}); }
    void SetEol(int aH) override { Call("set_eol", {I(aH)}); }
    int SetInputRates(int aS, int aD, int aA) override { return Call("set_input_rates", {I(aS), I(aD), I(aA)}); }
    int InputScanHz() override { return Call("input_scan_hz"); }
    int InputDigitalHz() override { return Call("input_digital_hz"); }
    int InputAdcHz() override { return Call("input_adc_hz"); }
    void SetScanJitter(double aF) override { Call("set_scan_jitter", {F(aF)}); }
    void SetScanTrigger(int aE) override { Call("set_scan_trigger", {I(aE)}); }
    void ScanTrigger() override { Call("scan_trigger"); }
    int SetFastGpio(int aOn) override { return Call("set_fast_gpio", {I(aOn)}); }
    int FastGpio() override { return Call("fast_gpio"); }
    int SetGateInterrupts(int aOn) override { return Call("set_gate_interrupts", {I(aOn)}); }
    int GateInterrupts() override { return Call("gate_interrupts"); }
    void SetGateHoldoffUs(int aUs) override { Call("set_gate_holdoff_us", {I(aUs)}); }
    std::string Stats() override { return "fake stats"; }
    void LedClearEngine() override { Call("led_clear_engine"); }
    int LedsInit() override { return Call("leds_init"); }
    void LedAnimationStop() override { Call("led_animation_stop"); }
    void LedSetButton(int aId, double aB) override { Call("led_set_button", {I(aId), F(aB)}); }
    void LedSetRgb(int aId, double aR, double aG, double aB, double aBr) override {
        Call("led_set_rgb", {I(aId), F(aR), F(aG), F(aB), F(aBr)});
    }
    void LedCommit() override { Call("led_commit"); }
    void LedAnimation(const std::string &aC, const std::string &aB) override { Call("led_animation", {S(aC), S(aB)}); }
    void LedSetDim(double aD) override { Call("led_set_dim", {F(aD)}); }
    void LedSetNoPwm(int aOn) override { Call("led_set_no_pwm", {I(aOn)}); }
    void LedSetStagger(int aOn) override { Call("led_set_stagger", {I(aOn)}); }
    void LedProgress(double aFraction, double aSeconds) override {
        Call("led_progress", {F(aFraction), F(aSeconds)});
    }
    void LedPoint(double aPosition, double aSpread, double aSeconds) override {
        Call("led_point", {F(aPosition), F(aSpread), F(aSeconds)});
    }
    // Not in the trace: the traces were recorded without it, and every mode
    // change calls it.
    void LedProgressShown(int) override {}
    void Shutdown() override { Call("shutdown"); }
    int ListenerStart() override { return Call("listener_start"); }
    void ListenerStop() override { Call("listener_stop"); }
    int ListenerRunning() override { return Call("listener_running"); }
    void ReadyWatch(const std::string &aE) override { Call("ready_watch", {S(aE)}); }
    // "ret ready_<engine> 1": that engine's answer, logged; without it the
    // engine is ready at once (not logged).
    int Ready(const std::string &aE) override {
        std::string key = "ready_" + aE;
        if (!mRet.count(key)) return 1;
        Log("ready", {S(aE)});
        return R(key);
    }
    int CardClipCount() override { return Call("card_clip_count"); }
    int TargetAdd(const std::string &aT, int aPort, int aForm, const std::string &aPrefix,
                  const std::string &aOwnPrefix) override {
        return Call("target_add", {S(aT), I(aPort), I(aForm), S(aPrefix), S(aOwnPrefix)});
    }
    int TargetBus(const std::string &aT, const std::string &aName, int aBus) override {
        return Call("target_bus", {S(aT), S(aName), I(aBus)});
    }
    void TargetRemove(const std::string &aT) override { Call("target_remove", {S(aT)}); }
    void TargetClear() override { Call("target_clear"); }
    void TargetSendFloat(const std::string &aT, const std::string &aName, double aV) override {
        Call("target_send_float", {S(aT), S(aName), F(aV)});
    }
    void TargetSendInt(const std::string &aT, const std::string &aName, int aV) override {
        Call("target_send_int", {S(aT), S(aName), I(aV)});
    }
    void TargetSendOwnInt(const std::string &aT, const std::string &aName, int aV) override {
        Call("target_send_own_int", {S(aT), S(aName), I(aV)});
    }
    void TargetSendOwnFloat(const std::string &aT, const std::string &aName, double aV) override {
        Call("target_send_own_float", {S(aT), S(aName), F(aV)});
    }
    void TargetSendOwnStrings(const std::string &aT, const std::string &aName,
                              const std::vector<std::string> &aArgs) override {
        std::vector<Value> args = {S(aT), S(aName)};
        for (auto &a : aArgs) args.push_back(S(a));
        Call("target_send_own_strings", args);
    }
    int TargetEncoder(const std::string &aT, int aId, int aMode) override {
        return Call("target_encoder", {S(aT), I(aId), I(aMode)});
    }
};

}  // namespace neb::fakes
