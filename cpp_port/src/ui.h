// ui.py: the encoders and LEDs on top of the control handler: pitch and speed,
// encoder pages, secondary controls, the instr selector and the configsettings
// page.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "classlogger.h"
#include "controlhandler.h"
#include "encoder.h"
#include "encoderpages.h"
#include "filehandler.h"
#include "inputs.h"
#include "nebio.h"
#include "scripts.h"

namespace neb {

// Longer than one clip report period, so steady clipping stays red.
constexpr long long CLIP_HOLD_MS = 8;
// Drawing the encoder LEDs every update cost a fifth of the main loop's CPU.
constexpr long long LED_DRAW_MS = 10;
extern const std::vector<std::string> BANKS;
extern const std::vector<std::string> ENGINE_MODES;
constexpr double LED_DIM_STEP = 0.02;
// How often a change from the web page (/config) is looked for.
constexpr long long WEB_REQUEST_MS = 500;
// Configsettings pages: one colour per pair of pages, pitch_pos the first.
constexpr long long CONFIG_PAGE_SIZE = 5;
constexpr long long CONFIG_PAGE_STEPS = 4;
constexpr long long POWER_STEPS = 4;
extern const std::vector<std::string> POWER_ORDER;

namespace ui {
// subprocess.Popen(command): systemctl reboot / restart nebulae.service.
extern std::function<void(const std::vector<std::string> &)> popen;
}  // namespace ui

class EncoderControlHandler;

class UserInterface {
public:
    explicit UserInterface(ControlHandler *controlhandler);

    void update();
    void trackInputClip();
    bool inputClipped() const { return now - clip_time < CLIP_HOLD_MS; }
    void showInputClip();
    void clearAllLEDs();
    void displayInstrSel();
    void animateEditFunction(const std::string &name);
    void animateBufferWrite();
    void animateBufferFailure();
    void animateRestoration();
    bool pressed_pitch() const { return pitch_click.state(); }
    bool pressed_speed() const { return speed_click.state(); }
    int clicked_pitch();
    int clicked_speed();
    int get_delta(const std::string &name) const;
    void set_speed_amount();
    void set_alt_speed_amount();
    EncoderPages *pagedEncoder(const std::string &name, const std::string &mode);
    void updatePagedEncoder(const std::string &name);
    void drawPageLeds(const std::string &name, EncoderPages &pages);
    void set_speed_leds(const std::string &mode);
    void update_speed(const std::string &mode);
    void updateLedDim();
    void applyLeds();
    void applyGates();
    void applyFastGpio();
    void applyWebRequest();
    void restartNebulae(const std::string &source);
    void updatePowerSelect();
    void setInstrSelBank(const std::string &bank, FileList &f_handle);
    void set_pitch_amount();
    void set_alt_pitch_amount();
    void set_pitch_leds(const std::string &mode);
    // (neg colour, neg brightness, pos colour, pos brightness)
    std::tuple<nebio::Color, double, nebio::Color, double> speedFactorLeds(double translated_speed);
    std::tuple<nebio::Color, double, nebio::Color, double> pitchLeds(const Value &pitch_amt);
    void turnConfigPage();
    void update_pitch(const std::string &mode);
    void set_rgb(const std::string &name, double r, double g, double b, double bright = 1.0) {
        ledDriver.set_rgb(name, r, g, b, bright);
    }
    void set_button_led(const std::string &name, double bright) { ledDriver.set_button_led(name, bright); }
    void cleanup();
    bool getReloadRequest() const { return reload_flag; }
    void setAltNextLed(const Value &mode);
    FileList &instrSelHandle() { return bankHandle(controlhandler->getInstrSelBank()); }
    FileList &bankHandle(const std::string &bank);
    std::string getNewInstr();  // PyError UnboundLocalError past the bank's files
    void refreshFileHandlers();
    void setCurrentInstr(const std::string &instr);
    nebio::Color blendColor(const nebio::Color &a, const nebio::Color &b, double amount) const;

    ControlHandler *controlhandler;
    std::optional<std::string> currentInstr;
    int ledState = 1;
    nebio::LedDriver ledDriver;
    Switch pitch_click{22};  // pitch encoder click GPIO
    Switch speed_click{26};  // speed encoder click GPIO
    EncoderWorker encoder_pitch{17, 27};
    EncoderWorker encoder_speed{6, 13};
    long long pitch_delay = 0, speed_delay = 0;
    int pitch_inc_dir = 0, speed_inc_dir = 0;
    long long encoder_delay_time = 500;
    long long now;
    bool pitch_blink_anim_flag = false;
    long long pitch_blink_timer;
    int delta_p = 0, delta_s = 0;
    Value speed_amount, alt_speed_amount = I(23), pitch_amount, alt_pitch_amount;
    std::string mode = "normal";
    std::unique_ptr<ScriptHandler> script_fhandle;
    bool scripts_shown = false;
    std::unique_ptr<FileHandler> instr_fhandle, sc_fhandle, puredata_fhandle, prog_fhandle;
    int bank_shift_counter = 0;
    std::map<std::string, std::pair<long long, long long>> instr_sel_saved;  // bank -> (idx, offset)
    bool reload_flag = false;  // reload the whole program
    double alt_file_bright = 0.0, alt_file_cnt = 0.0;
    int blink_counter = 0;
    bool prev_blink = false, blink = false;
    long long time_pressed_pitch, time_pressed_speed;
    bool speed_turned_held = false;  // blocks the instr selector
    std::map<std::string, long long> page_jump_delay{{"speed", 0}, {"pitch", 0}};
    std::map<std::string, int> page_inc_dir{{"speed", 0}, {"pitch", 0}};
    bool ignore_next_pitch_click = false, ignore_next_speed_click = false;
    bool restoreDefaultsFlag = false;
    ControlHandler *clip_handler = nullptr;
    int clip_count = 0;
    long long clip_time = -CLIP_HOLD_MS;
    bool clip_shown = false;
    long long led_draw_time = -LED_DRAW_MS;
    bool draw_leds = true;
    bool led_dim_mode = false;
    double led_dim;
    bool power_select_mode = false;
    int power_select = 0, power_select_acc = 0;
    long long config_page_acc = 0;
    long long web_request_time = 0;

private:
    EncoderControlHandler *encoders();  // nullptr: a bank without encoder pages
    Logger log_{"UserInterface"};
};

}  // namespace neb
