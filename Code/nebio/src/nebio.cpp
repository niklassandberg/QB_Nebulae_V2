#include "nebio.h"

#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "cardclip.h"
#include "inputs.h"
#include "leds.h"
#include "links.h"
#include "log.h"

namespace nebio {

namespace {
std::mutex gErrorMutex;
char gErrorText[512] = "";
}  // namespace

void SetLastError(const std::string &aMsg) {
    std::lock_guard<std::mutex> lock(gErrorMutex);
    std::snprintf(gErrorText, sizeof(gErrorText), "%s", aMsg.c_str());
}

const char *LastError() { return gErrorText; }

}  // namespace nebio

using nebio::CardClip;
using nebio::Inputs;
using nebio::Leds;

extern "C" {

// ---- lifetime --------------------------------------------------------------

int nebio_inputs_init(void) { return Inputs::Instance().Init(); }
int nebio_leds_init(void) { return Leds::Instance().Init(); }

void nebio_shutdown(void) {
    nebio::StopListener();
    nebio::TheTargets().Clear();
    Leds::Instance().Shutdown();
    Inputs::Instance().Shutdown();
}

const char *nebio_last_error(void) { return nebio::LastError(); }

// ---- inputs ----------------------------------------------------------------

long long nebio_snapshot(void) { return Inputs::Instance().Snapshot(); }
int nebio_sr_bits(void) { return Inputs::Instance().SrBits(); }
int nebio_gpio_level(int aBcmPin) { return Inputs::Instance().GpioLevel(aBcmPin); }
int nebio_adc_code(int aDevice, int aChannel) { return Inputs::Instance().AdcCode(aDevice, aChannel); }
int nebio_adc_codes(int *aOut, int aN) { return Inputs::Instance().AdcCodes(aOut, aN); }
int nebio_gpio_levels(int *aOut, int aN) { return Inputs::Instance().GpioLevels(aOut, aN); }
int nebio_encoder_id(int aPinA, int aPinB) { return Inputs::Instance().EncoderId(aPinA, aPinB); }
int nebio_encoder_steps(int aId) { return Inputs::Instance().EncoderSteps(aId); }
int nebio_encoder_raw(int aId) { return Inputs::Instance().EncoderRaw(aId) ? 1 : 0; }
void nebio_set_eol(int aHigh) { Inputs::Instance().SetEol(aHigh); }
int nebio_set_input_rates(int aScanHz, int aDigitalHz, int aAdcHz) {
    return Inputs::Instance().SetRates(aScanHz, aDigitalHz, aAdcHz);
}
int nebio_input_scan_hz(void) { return Inputs::Instance().ScanHz(); }
int nebio_input_digital_hz(void) { return Inputs::Instance().DigitalHz(); }
int nebio_set_fast_gpio(int aOn) { return Inputs::Instance().SetFastGpio(aOn != 0); }
int nebio_fast_gpio(void) { return Inputs::Instance().FastGpio() ? 1 : 0; }
int nebio_set_gate_interrupts(int aOn) { return Inputs::Instance().SetGateInterrupts(aOn != 0); }
int nebio_gate_interrupts(void) { return Inputs::Instance().GateInterrupts() ? 1 : 0; }
void nebio_set_gate_holdoff_us(int aUs) { Inputs::Instance().SetGateHoldoffUs(aUs); }
int nebio_gate_holdoff_us(void) { return Inputs::Instance().GateHoldoffUs(); }
int nebio_input_adc_hz(void) { return Inputs::Instance().AdcHz(); }
void nebio_set_scan_jitter(double aFraction) { Inputs::Instance().SetScanJitter(aFraction); }
void nebio_set_scan_trigger(int aExternal) { Inputs::Instance().SetScanTrigger(aExternal != 0); }
void nebio_scan_trigger(void) { Inputs::Instance().ScanTrigger(); }

// ---- LEDs ------------------------------------------------------------------

void nebio_led_set_button(int aId, double aBrightness) { Leds::Instance().SetButton(aId, aBrightness); }
void nebio_led_set_rgb(int aId, double aR, double aG, double aB, double aBrightness) {
    Leds::Instance().SetRgb(aId, aR, aG, aB, aBrightness);
}
void nebio_led_commit(void) { Leds::Instance().Commit(); }
void nebio_led_animation(const char *aColor, const char *aBehavior) {
    Leds::Instance().Animation(aColor ? aColor : "", aBehavior ? aBehavior : "");
}
void nebio_led_animation_stop(void) { Leds::Instance().AnimationStop(); }
void nebio_led_clear_engine(void) { Leds::Instance().ClearEngine(); }
void nebio_led_set_dim(double aDim) { Leds::Instance().SetDim(aDim); }
void nebio_led_set_no_pwm(int aOn) { Leds::Instance().SetNoPwm(aOn != 0); }
void nebio_led_set_stagger(int aOn) { Leds::Instance().SetStagger(aOn != 0); }
void nebio_led_progress(double aFraction, double aSeconds) {
    Leds::Instance().SetProgress(aFraction, aSeconds);
}
void nebio_led_point(double aPosition, double aSpread, double aSeconds) {
    Leds::Instance().SetPoint(aPosition, aSpread, aSeconds);
}
void nebio_led_progress_shown(int aOn) { Leds::Instance().SetProgressShown(aOn != 0); }

// ---- Engines (OSC) ---------------------------------------------------------

int nebio_listener_start(void) { return nebio::StartListener() ? 0 : -1; }
void nebio_listener_stop(void) { nebio::StopListener(); }
int nebio_listener_running(void) { return nebio::ListenerRunning(); }

int nebio_ready_watch(const char *aEngine) { return nebio::ReadyWatch(aEngine ? aEngine : "") ? 0 : -1; }
int nebio_ready(const char *aEngine) { return nebio::Ready(aEngine ? aEngine : ""); }
int nebio_idle(const char *aEngine) { return nebio::Idle(aEngine ? aEngine : ""); }

// ---- Targets (OSC) ---------------------------------------------------------

namespace {
std::string Text(const char *aText) { return aText ? aText : ""; }

// A raw encoder's two RGB LEDs show the engine's colours: pitch (0) ->
// NEBIO_RGB_PITCH_POS/NEG, speed (1) -> NEBIO_RGB_SPEED_POS/NEG.
void EncoderLedsToRaw() {
    for (int id = 0; id < 2; ++id) {
        bool raw = Inputs::Instance().EncoderRaw(id);
        Leds::Instance().SetEngineOwned(id * 2, raw);
        Leds::Instance().SetEngineOwned(id * 2 + 1, raw);
    }
}

// A target's encoders changed (or it went): the input thread and the LEDs
// follow.
void TargetEncodersChanged() {
    Inputs::Instance().TargetEncodersChanged();
    EncoderLedsToRaw();
}
}  // namespace

int nebio_target_add(const char *aTarget, int aPort, int aForm, const char *aPrefix,
                     const char *aOwnPrefix) {
    if (aForm != NEBIO_FORM_PATH && aForm != NEBIO_FORM_BUS) return -1;
    nebio::Form form = aForm == NEBIO_FORM_BUS ? nebio::Form::kBus : nebio::Form::kPath;
    bool added =
        nebio::TheTargets().Add(Text(aTarget), aPort, form, Text(aPrefix), Text(aOwnPrefix));
    // A replaced target's raw encoders are gone.
    TargetEncodersChanged();
    return added ? 0 : -1;
}
int nebio_target_bus(const char *aTarget, const char *aName, int aBus) {
    return nebio::TheTargets().SetBus(Text(aTarget), Text(aName), aBus) ? 0 : -1;
}
void nebio_target_remove(const char *aTarget) {
    nebio::TheTargets().Remove(Text(aTarget));
    TargetEncodersChanged();
}
void nebio_target_clear(void) {
    nebio::TheTargets().Clear();
    TargetEncodersChanged();
}
int nebio_target_exists(const char *aTarget) { return nebio::TheTargets().Has(Text(aTarget)) ? 1 : 0; }
void nebio_target_send_float(const char *aTarget, const char *aName, double aValue) {
    nebio::TheTargets().Send(Text(aTarget), Text(aName), aValue);
}
void nebio_target_send_int(const char *aTarget, const char *aName, int aValue) {
    nebio::TheTargets().SendInt(Text(aTarget), Text(aName), aValue);
}
void nebio_target_send_own_int(const char *aTarget, const char *aName, int aValue) {
    nebio::TheTargets().SendOwnInt(Text(aTarget), Text(aName), aValue);
}
void nebio_target_send_own_float(const char *aTarget, const char *aName, double aValue) {
    nebio::TheTargets().SendOwnFloat(Text(aTarget), Text(aName), aValue);
}
void nebio_target_send_own_strings(const char *aTarget, const char *aName,
                                   const char *const *aArgs, int aCount) {
    std::vector<std::string> args;
    for (int i = 0; i < aCount; ++i) args.push_back(Text(aArgs[i]));
    nebio::TheTargets().SendOwnStrings(Text(aTarget), Text(aName), args);
}
int nebio_target_encoder(const char *aTarget, int aId, int aMode) {
    nebio::EncoderMode mode;
    switch (aMode) {
        case NEBIO_ENCODER_OFF: mode = nebio::EncoderMode::kOff; break;
        case NEBIO_ENCODER_RAW: mode = nebio::EncoderMode::kRaw; break;
        case NEBIO_ENCODER_CLICK: mode = nebio::EncoderMode::kClick; break;
        default: return -1;
    }
    bool ok = Inputs::Instance().SetTargetEncoder(Text(aTarget), aId, mode);
    EncoderLedsToRaw();
    return ok ? 0 : -1;
}

// ---- Codec card ------------------------------------------------------------

int nebio_card_clip_count(void) { return CardClip::Instance().Count(); }

// ---- diagnostics -----------------------------------------------------------

const char *nebio_stats(void) {
    static char sBuf[160];
    Inputs::Instance().Stats(sBuf, sizeof(sBuf));
    return sBuf;
}

}  // extern "C"
