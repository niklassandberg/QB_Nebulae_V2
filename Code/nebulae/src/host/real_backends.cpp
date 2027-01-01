// The production backends: nebio's C functions and libasound, for the Pi
// programs. The tests pass fakes.
#include <alsa/asoundlib.h>

#include "host/real_backends.h"
#include "../../../nebio/include/nebio.h"

namespace neb {

class RealNebioC : public NebioC {
public:
    int InputsInit() override { return nebio_inputs_init(); }
    std::string LastError() override {
        const char *e = nebio_last_error();
        return e ? e : "";
    }
    long long Snapshot() override { return nebio_snapshot(); }
    int SrBits() override { return nebio_sr_bits(); }
    int AdcCodes(int *aOut, int aN) override { return nebio_adc_codes(aOut, aN); }
    int GpioLevels(int *aOut, int aN) override { return nebio_gpio_levels(aOut, aN); }
    int EncoderId(int aA, int aB) override { return nebio_encoder_id(aA, aB); }
    int EncoderSteps(int aId) override { return nebio_encoder_steps(aId); }
    int EncoderRaw(int aId) override { return nebio_encoder_raw(aId); }
    void SetEol(int aHigh) override { nebio_set_eol(aHigh); }
    int SetInputRates(int aS, int aD, int aA) override { return nebio_set_input_rates(aS, aD, aA); }
    int InputScanHz() override { return nebio_input_scan_hz(); }
    int InputDigitalHz() override { return nebio_input_digital_hz(); }
    int InputAdcHz() override { return nebio_input_adc_hz(); }
    void SetScanJitter(double aF) override { nebio_set_scan_jitter(aF); }
    void SetScanTrigger(int aE) override { nebio_set_scan_trigger(aE); }
    void ScanTrigger() override { nebio_scan_trigger(); }
    int SetFastGpio(int aOn) override { return nebio_set_fast_gpio(aOn); }
    int FastGpio() override { return nebio_fast_gpio(); }
    int SetGateInterrupts(int aOn) override { return nebio_set_gate_interrupts(aOn); }
    int GateInterrupts() override { return nebio_gate_interrupts(); }
    void SetGateHoldoffUs(int aUs) override { nebio_set_gate_holdoff_us(aUs); }
    std::string Stats() override {
        const char *s = nebio_stats();
        return s ? s : "";
    }
    void LedClearEngine() override { nebio_led_clear_engine(); }
    int LedsInit() override { return nebio_leds_init(); }
    void LedAnimationStop() override { nebio_led_animation_stop(); }
    void LedSetButton(int aId, double aB) override { nebio_led_set_button(aId, aB); }
    void LedSetRgb(int aId, double aR, double aG, double aB, double aBr) override { nebio_led_set_rgb(aId, aR, aG, aB, aBr); }
    void LedCommit() override { nebio_led_commit(); }
    void LedAnimation(const std::string &aC, const std::string &aB) override {
        nebio_led_animation(aC.c_str(), aB.c_str());
    }
    void LedSetDim(double aD) override { nebio_led_set_dim(aD); }
    void LedSetNoPwm(int aOn) override { nebio_led_set_no_pwm(aOn); }
    void LedSetStagger(int aOn) override { nebio_led_set_stagger(aOn); }
    void LedProgress(double aFraction, double aSeconds) override {
        nebio_led_progress(aFraction, aSeconds);
    }
    void LedPoint(double aPosition, double aSpread, double aSeconds) override {
        nebio_led_point(aPosition, aSpread, aSeconds);
    }
    void LedProgressShown(int aOn) override { nebio_led_progress_shown(aOn); }
    void Shutdown() override { nebio_shutdown(); }
    int ListenerStart() override { return nebio_listener_start(); }
    void ListenerStop() override { nebio_listener_stop(); }
    int ListenerRunning() override { return nebio_listener_running(); }
    int Idle(const std::string &aEngine) override { return nebio_idle(aEngine.c_str()); }
    void ReadyWatch(const std::string &aEngine) override { nebio_ready_watch(aEngine.c_str()); }
    int Ready(const std::string &aEngine) override { return nebio_ready(aEngine.c_str()); }
    int CardClipCount() override { return nebio_card_clip_count(); }
    int TargetAdd(const std::string &aT, int aPort, int aForm, const std::string &aPrefix,
                  const std::string &aOwnPrefix) override {
        return nebio_target_add(aT.c_str(), aPort, aForm, aPrefix.c_str(), aOwnPrefix.c_str());
    }
    int TargetBus(const std::string &aT, const std::string &aName, int aBus) override {
        return nebio_target_bus(aT.c_str(), aName.c_str(), aBus);
    }
    void TargetRemove(const std::string &aT) override { nebio_target_remove(aT.c_str()); }
    void TargetClear() override { nebio_target_clear(); }
    void TargetSendFloat(const std::string &aT, const std::string &aName, double aV) override {
        nebio_target_send_float(aT.c_str(), aName.c_str(), aV);
    }
    void TargetSendInt(const std::string &aT, const std::string &aName, int aV) override {
        nebio_target_send_int(aT.c_str(), aName.c_str(), aV);
    }
    void TargetSendOwnInt(const std::string &aT, const std::string &aName, int aV) override {
        nebio_target_send_own_int(aT.c_str(), aName.c_str(), aV);
    }
    void TargetSendOwnFloat(const std::string &aT, const std::string &aName, double aV) override {
        nebio_target_send_own_float(aT.c_str(), aName.c_str(), aV);
    }
    void TargetSendOwnStrings(const std::string &aT, const std::string &aName,
                              const std::vector<std::string> &aArgs) override {
        std::vector<const char *> args;
        for (auto &a : aArgs) args.push_back(a.c_str());
        nebio_target_send_own_strings(aT.c_str(), aName.c_str(), args.data(),
                                      static_cast<int>(args.size()));
    }
    int TargetEncoder(const std::string &aT, int aId, int aMode) override {
        return nebio_target_encoder(aT.c_str(), aId, aMode);
    }
};

class AlsaAsound : public Asound {
public:
    int MixerOpen(void **aM, int aMode) override {
        return snd_mixer_open(reinterpret_cast<snd_mixer_t **>(aM), aMode);
    }
    int MixerAttach(void *aM, const std::string &aD) override { return snd_mixer_attach(Mx(aM), aD.c_str()); }
    int MixerDetach(void *aM, const std::string &aD) override { return snd_mixer_detach(Mx(aM), aD.c_str()); }
    int MixerSelemRegister(void *aM) override { return snd_mixer_selem_register(Mx(aM), nullptr, nullptr); }
    int MixerLoad(void *aM) override { return snd_mixer_load(Mx(aM)); }
    int MixerClose(void *aM) override { return snd_mixer_close(Mx(aM)); }
    void *MixerFindSelemName(void *aM, const std::string &aName) override {
        snd_mixer_selem_id_t *sid;
        snd_mixer_selem_id_alloca(&sid);
        snd_mixer_selem_id_set_name(sid, aName.c_str());
        snd_mixer_selem_id_set_index(sid, 0);
        return snd_mixer_find_selem(Mx(aM), sid);
    }
    int SelemIdMalloc(void **aSid) override {
        return snd_mixer_selem_id_malloc(reinterpret_cast<snd_mixer_selem_id_t **>(aSid));
    }
    void SelemIdSetName(void *aSid, const std::string &aN) override {
        snd_mixer_selem_id_set_name(static_cast<snd_mixer_selem_id_t *>(aSid), aN.c_str());
    }
    void SelemIdSetIndex(void *aSid, unsigned aI) override {
        snd_mixer_selem_id_set_index(static_cast<snd_mixer_selem_id_t *>(aSid), aI);
    }
    void *MixerFindSelem(void *aM, void *aSid) override {
        return snd_mixer_find_selem(Mx(aM), static_cast<snd_mixer_selem_id_t *>(aSid));
    }
    int SelemSetCaptureVolume(void *aE, int aCh, long aV) override {
        return snd_mixer_selem_set_capture_volume(El(aE), static_cast<snd_mixer_selem_channel_id_t>(aCh), aV);
    }
    int SelemSetPlaybackSwitchAll(void *aE, int aV) override {
        return snd_mixer_selem_set_playback_switch_all(El(aE), aV);
    }

private:
    static snd_mixer_t *Mx(void *aM) { return static_cast<snd_mixer_t *>(aM); }
    static snd_mixer_elem_t *El(void *aE) { return static_cast<snd_mixer_elem_t *>(aE); }
};

NebioC &TheRealNebioC() {
    static RealNebioC sC;
    return sC;
}

Asound &TheAlsaAsound() {
    static AlsaAsound sA;
    return sA;
}

}  // namespace neb
