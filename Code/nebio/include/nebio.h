/*
 * nebio - hardware and communication layer for QB Nebulae V2, used by
 * Nebulae; the Python test tools load it with ctypes. Its threads never call
 * back into its user. All functions are thread-safe.
 */
#ifndef NEBIO_H
#define NEBIO_H

#ifdef __cplusplus
extern "C" {
#endif

#define NEBIO_API __attribute__((visibility("default")))

/* ---- lifetime ---------------------------------------------------------- */

/* Opens GPIO/SPI and starts the input thread. Idempotent. 0 = ok. */
NEBIO_API int nebio_inputs_init(void);
/* Opens I2C/PCA9685 + reset LED and starts the LED threads. Idempotent. */
NEBIO_API int nebio_leds_init(void);
/* Stops all threads and releases hardware. Safe to call more than once. */
NEBIO_API void nebio_shutdown(void);
/* Text of the last error (static buffer, valid until the next error). */
NEBIO_API const char *nebio_last_error(void);

/* ---- inputs ------------------------------------------------------------ */

/* One consistent picture of all inputs. Waits (max ~10 ms) for a fresh ADC
 * scan; presses shorter than a snapshot are stretched. Returns the snapshot
 * number, -1 on error. */
NEBIO_API long long nebio_snapshot(void);
/* Shift register bits (bit i = CD4021 input i) from the last snapshot. */
NEBIO_API int nebio_sr_bits(void);
/* Raw level (0/1) of a BCM pin from the last snapshot, -1 if not an input. */
NEBIO_API int nebio_gpio_level(int aBcmPin);
/* device 0 = CV, 1 = POT. */
NEBIO_API int nebio_adc_code(int aDevice, int aChannel);
/* out[device * 8 + channel]; returns how many were copied. */
NEBIO_API int nebio_adc_codes(int *aOut, int aN);
/* out[pin] as nebio_gpio_level, n <= 64. */
NEBIO_API int nebio_gpio_levels(int *aOut, int aN);
/* -1 if unknown. */
NEBIO_API int nebio_encoder_id(int aPinA, int aPinB);
/* Steps since the last call (then reset to 0). Always 0 while the encoder is raw. */
NEBIO_API int nebio_encoder_steps(int aId);
/* rawencoder. On: steps ("<prefix>/enc/<name> i") and clicks
 * ("<prefix>/enc/<name>/click i") go to the engine (nebio_engine_set),
 * which owns the encoder's LEDs ("/neb/led/<name>_pos|_neg r g b" to the
 * listener on 3011). Off: a held click gets its release. */
NEBIO_API void nebio_encoder_set_raw(int aId, int aOn);
NEBIO_API int  nebio_encoder_raw(int aId);
/* Only the clicks go to the engine (hybrid encoders). */
NEBIO_API void nebio_encoder_set_click(int aId, int aOn);
/* The bank's engine: where the raw encoders go.
 * prefix: of the raw encoders' paths, "/sclang", "/pd" or "/<program>". */
#define NEBIO_ENGINE_SCLANG 1   /* sclang, 3010 */
#define NEBIO_ENGINE_OSC    2   /* nebio_osc_open's port */
NEBIO_API void nebio_engine_set(int aTarget, const char *aPrefix);
/* End-of-loop gate output (GPIO 16). */
NEBIO_API void nebio_set_eol(int aHigh);
/* scan_hz 100-2000: encoders. digital_hz: buttons, clicks, gates. adc_hz:
 * MCP3208, also the maximum snapshot rate. Both 1..scan_hz, rounded to every
 * nth scan. -1 for invalid values. */
NEBIO_API int nebio_set_input_rates(int aScanHz, int aDigitalHz, int aAdcHz);
NEBIO_API int nebio_input_scan_hz(void);
NEBIO_API int nebio_input_digital_hz(void);
NEBIO_API int nebio_input_adc_hz(void);
/* Against the scans' tone in the audio. Jitter: +-fraction per interval (max
 * 0.9). Trigger: one scan per nebio_scan_trigger() instead of the timer. */
NEBIO_API void nebio_set_scan_jitter(double aFraction);
NEBIO_API void nebio_set_scan_trigger(int aExternal);
NEBIO_API void nebio_scan_trigger(void);
/* /dev/gpiomem instead of libgpiod, Pi 1-4 only. -1: the self-check failed
 * and libgpiod stays. After nebio_inputs_init(). */
NEBIO_API int nebio_set_fast_gpio(int aOn);
NEBIO_API int nebio_fast_gpio(void);
/* Gate inputs (Nebulae sets it from configsettings, default off). On (the
 * library's default until set): edge events, each edge a kernel interrupt, the
 * lowest latency; a slow or noisy gate gives hundreds per edge. Off: read on
 * every scan with no interrupts, as a Schmitt trigger: a change counts at
 * once, then the pin is ignored for the hold-off (0-100000 us, default 5000).
 * -1 when the system has no edge events (the gates are always polled). */
NEBIO_API int nebio_set_gate_interrupts(int aOn);
NEBIO_API int nebio_gate_interrupts(void);
NEBIO_API void nebio_set_gate_holdoff_us(int aUs);
NEBIO_API int nebio_gate_holdoff_us(void);

/* ---- LEDs -------------------------------------------------------------- */

#define NEBIO_LED_RECORD 0
#define NEBIO_LED_NEXT   1
#define NEBIO_LED_SOURCE 2
#define NEBIO_LED_FREEZE 3
#define NEBIO_LED_RESET  4
#define NEBIO_RGB_PITCH_POS 0
#define NEBIO_RGB_PITCH_NEG 1
#define NEBIO_RGB_SPEED_POS 2
#define NEBIO_RGB_SPEED_NEG 3

/* Staged until nebio_led_commit(); the reset LED is immediate. */
NEBIO_API void nebio_led_set_button(int aId, double aBrightness);
NEBIO_API void nebio_led_set_rgb(int aId, double aR, double aG, double aB, double aBrightness);
NEBIO_API void nebio_led_commit(void);

/* Drawn over everything until stopped. color: "booting", "loading",
 * "loadingusb", "updating", "error", "calibration", "wifi", "compiling".
 * behavior: "cycle", "pulse", "rainbow". */
NEBIO_API void nebio_led_animation(const char *aColor, const char *aBehavior);
NEBIO_API void nebio_led_animation_stop(void);
NEBIO_API void nebio_led_clear_sc(void);
/* 0 = off .. 1 = full, every LED. */
NEBIO_API void nebio_led_set_dim(double aDim);
/* File and freeze LEDs fully on or off: their PWM is heard in the audio. */
NEBIO_API void nebio_led_set_no_pwm(int aOn);
/* The LED channels start their PWM pulses at different points. */
NEBIO_API void nebio_led_set_stagger(int aOn);
/* A bar on the five button LEDs (record, file, source, reset, freeze),
 * 0 .. 1: 0.3 = record full, file half. Over the UI and an animation until
 * a value < 0 gives the LEDs back, or, with seconds > 0 (tenths, the rest
 * cut off), that long after the last call. Also "/neb/led/progress <0..1>
 * [<1..10 s>]" on 3011. */
NEBIO_API void nebio_led_progress(double aFraction, double aSeconds);
/* One point on the same five LEDs instead of a bar: position 0..1 (0 =
 * record, 1 = freeze), spread 0..1 (0: fades only between the two nearest
 * LEDs, 0.5: the neighbours half, 1: wider still). Takes the bar's place;
 * < 0 and seconds as there. Also "/neb/led/point <0..1> [<spread>] [<1..10 s>]". */
NEBIO_API void nebio_led_point(double aPosition, double aSpread, double aSeconds);
/* 0 while Nebulae needs the button LEDs itself (instr selector, secondary
 * controls): the engine's bar or point is kept, not shown. 1 (the default):
 * shown. */
NEBIO_API void nebio_led_progress_shown(int aOn);

/* ---- SuperCollider (OSC) ----------------------------------------------- */

NEBIO_API int  nebio_sc_open_sender(void);      /* to 127.0.0.1:3010 */
NEBIO_API void nebio_sc_close_sender(void);
NEBIO_API int  nebio_sc_sender_open(void);
/* On :3011, for every engine: "/neb/led/..." (nebio_encoder_set_raw), "/neb/sc/ready",
   "/neb/sc/idle". */
NEBIO_API int  nebio_sc_start_listener(void);
NEBIO_API void nebio_sc_stop_listener(void);
NEBIO_API int  nebio_sc_listener_running(void);

/* Always sent. */
NEBIO_API void nebio_sc_send_path_int(const char *aPath, int aValue);
NEBIO_API void nebio_sc_send_path_float(const char *aPath, double aValue);
/* "/sclang/loadScFile <file> <routes>", always sent. routes: "scsynth:<name>=<bus>
   ... sclang:<name> ...", the /scsynth/ and /sclang/ paths of its nebconfig block. */
NEBIO_API void nebio_sc_load(const char *aFile, const char *aRoutes);

/* Set by "/neb/sc/ready" from sclang. */
NEBIO_API int  nebio_sc_synth_is_up(void);
NEBIO_API void nebio_sc_set_synth_down(void);
/* Until "/neb/sc/ready" arrives, at most seconds; 1: it is up. */
NEBIO_API int  nebio_sc_wait_synth_up(double aSeconds);
/* Set by "/neb/sc/idle" (the old patch gone, scsynth silent); cleared with the
   ready flag by nebio_sc_set_synth_down. */
NEBIO_API int  nebio_sc_idle(void);

/* ---- Engine of the Pd or programs bank (OSC to its port) ----------------- */

/* To 127.0.0.1:<port>; opening again changes the port. */
NEBIO_API int  nebio_osc_open(int aPort);
NEBIO_API void nebio_osc_close(void);
/* Always sent. */
NEBIO_API void nebio_osc_send_float(const char *aPath, double aValue);
/* /c_set <bus> <value> to scsynth (127.0.0.1:57110). Never blocks. */
NEBIO_API void nebio_scsynth_set(int aBus, double aValue);

/* ---- Codec card ---------------------------------------------------------- */

/* Clipped input samples counted by the card driver; only changes matter.
 * -1: the driver has no counter. */
NEBIO_API int  nebio_card_clip_count(void);

/* ---- diagnostics ------------------------------------------------------- */

/* One line with scan rate, snapshot rate and worst scan time. */
NEBIO_API const char *nebio_stats(void);

#ifdef __cplusplus
}
#endif

#endif
