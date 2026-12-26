// The production backends: nebio's C functions and libasound, for the Pi
// programs. The tests pass fakes.
#include <alsa/asoundlib.h>

#include "real_backends.h"
#include "../../nebio/include/nebio.h"

namespace neb {

class RealNebioC : public NebioC {
public:
    int inputs_init() override { return nebio_inputs_init(); }
    std::string last_error() override {
        const char *e = nebio_last_error();
        return e ? e : "";
    }
    long long snapshot() override { return nebio_snapshot(); }
    int sr_bits() override { return nebio_sr_bits(); }
    int adc_codes(int *aOut, int aN) override { return nebio_adc_codes(aOut, aN); }
    int gpio_levels(int *aOut, int aN) override { return nebio_gpio_levels(aOut, aN); }
    int encoder_id(int aA, int aB) override { return nebio_encoder_id(aA, aB); }
    int encoder_steps(int aId) override { return nebio_encoder_steps(aId); }
    void encoder_set_raw(int aId, int aOn) override { nebio_encoder_set_raw(aId, aOn); }
    int encoder_raw(int aId) override { return nebio_encoder_raw(aId); }
    void encoder_set_click(int aId, int aOn) override { nebio_encoder_set_click(aId, aOn); }
    void engine_set(int aTarget, const std::string &aPrefix) override { nebio_engine_set(aTarget, aPrefix.c_str()); }
    void set_eol(int aHigh) override { nebio_set_eol(aHigh); }
    int set_input_rates(int aS, int aD, int aA) override { return nebio_set_input_rates(aS, aD, aA); }
    int input_scan_hz() override { return nebio_input_scan_hz(); }
    int input_digital_hz() override { return nebio_input_digital_hz(); }
    int input_adc_hz() override { return nebio_input_adc_hz(); }
    void set_scan_jitter(double aF) override { nebio_set_scan_jitter(aF); }
    void set_scan_trigger(int aE) override { nebio_set_scan_trigger(aE); }
    void scan_trigger() override { nebio_scan_trigger(); }
    int set_fast_gpio(int aOn) override { return nebio_set_fast_gpio(aOn); }
    int fast_gpio() override { return nebio_fast_gpio(); }
    int set_gate_interrupts(int aOn) override { return nebio_set_gate_interrupts(aOn); }
    int gate_interrupts() override { return nebio_gate_interrupts(); }
    void set_gate_holdoff_us(int aUs) override { nebio_set_gate_holdoff_us(aUs); }
    std::string stats() override {
        const char *s = nebio_stats();
        return s ? s : "";
    }
    void led_clear_sc() override { nebio_led_clear_sc(); }
    int leds_init() override { return nebio_leds_init(); }
    void led_animation_stop() override { nebio_led_animation_stop(); }
    void led_set_button(int aId, double aB) override { nebio_led_set_button(aId, aB); }
    void led_set_rgb(int aId, double aR, double aG, double aB, double aBr) override { nebio_led_set_rgb(aId, aR, aG, aB, aBr); }
    void led_commit() override { nebio_led_commit(); }
    void led_animation(const std::string &aC, const std::string &aB) override {
        nebio_led_animation(aC.c_str(), aB.c_str());
    }
    void led_set_dim(double aD) override { nebio_led_set_dim(aD); }
    void led_set_no_pwm(int aOn) override { nebio_led_set_no_pwm(aOn); }
    void led_set_stagger(int aOn) override { nebio_led_set_stagger(aOn); }
    void led_progress(double aFraction, double aSeconds) override {
        nebio_led_progress(aFraction, aSeconds);
    }
    void led_point(double aPosition, double aSpread, double aSeconds) override {
        nebio_led_point(aPosition, aSpread, aSeconds);
    }
    void led_progress_shown(int aOn) override { nebio_led_progress_shown(aOn); }
    void shutdown() override { nebio_shutdown(); }
    int sc_open_sender() override { return nebio_sc_open_sender(); }
    void sc_close_sender() override { nebio_sc_close_sender(); }
    int sc_sender_open() override { return nebio_sc_sender_open(); }
    int sc_start_listener() override { return nebio_sc_start_listener(); }
    void sc_stop_listener() override { nebio_sc_stop_listener(); }
    int sc_listener_running() override { return nebio_sc_listener_running(); }
    void sc_send_path_int(const std::string &aP, int aV) override { nebio_sc_send_path_int(aP.c_str(), aV); }
    void sc_send_path_float(const std::string &aP, double aV) override { nebio_sc_send_path_float(aP.c_str(), aV); }
    void sc_load(const std::string &aF, const std::string &aR) override { nebio_sc_load(aF.c_str(), aR.c_str()); }
    int sc_synth_is_up() override { return nebio_sc_synth_is_up(); }
    void sc_set_synth_down() override { nebio_sc_set_synth_down(); }
    int card_clip_count() override { return nebio_card_clip_count(); }
    int osc_open(int aPort) override { return nebio_osc_open(aPort); }
    void osc_close() override { nebio_osc_close(); }
    void osc_send_float(const std::string &aP, double aV) override { nebio_osc_send_float(aP.c_str(), aV); }
    void scsynth_set(int aBus, double aV) override { nebio_scsynth_set(aBus, aV); }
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
