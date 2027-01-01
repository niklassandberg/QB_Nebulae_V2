#include "nebio.h"

#include <mutex>
#include <string>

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
    nebio::Engine().Close();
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
void nebio_encoder_set_raw(int aId, int aOn) {
    if (aId < 0 || aId > 1) return;
    Inputs::Instance().SetEncoderRaw(aId, aOn != 0);
    // pitch (0) -> NEBIO_RGB_PITCH_POS/NEG, speed (1) -> NEBIO_RGB_SPEED_POS/NEG
    Leds::Instance().SetEngineOwned(aId * 2, aOn != 0);
    Leds::Instance().SetEngineOwned(aId * 2 + 1, aOn != 0);
}
int nebio_encoder_raw(int aId) { return Inputs::Instance().EncoderRaw(aId) ? 1 : 0; }
void nebio_encoder_set_click(int aId, int aOn) { Inputs::Instance().SetEncoderClick(aId, aOn != 0); }
void nebio_engine_set(const char *aPrefix) {
    Inputs::Instance().SetEnginePrefix(aPrefix ? aPrefix : "");
}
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

int nebio_osc_open(int aPort) { return nebio::Engine().Open(aPort) ? 0 : -1; }
void nebio_osc_close(void) { nebio::Engine().Close(); }
int nebio_osc_is_open(void) { return nebio::Engine().IsOpen() ? 1 : 0; }
void nebio_osc_send_int(const char *aPath, int aValue) { nebio::Engine().SendInt(aPath, aValue); }
void nebio_osc_send_float(const char *aPath, double aValue) { nebio::Engine().SendFloat(aPath, aValue); }
void nebio_osc_send_int_float(int aPort, const char *aPath, int aI, double aF) {
    lo_message m = lo_message_new();
    lo_message_add_int32(m, aI);
    lo_message_add_float(m, static_cast<float>(aF));
    nebio::PortTarget(aPort).Send(aPath, m);
}
void nebio_osc_send_strings(int aPort, const char *aPath, const char *const *aArgs, int aCount) {
    nebio::SendStrings(aPort, aPath, aArgs, aCount);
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
