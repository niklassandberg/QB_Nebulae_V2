#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "configsettings.h"
#include "controlhandlerEncoders.h"
#include "nebconfig.h"

namespace neb {

const std::vector<std::string> BANKS = {"instr", "supercollider", "puredata", "programs", "configsettings"};
const std::vector<std::string> ENGINE_MODES = {"supercollider", "programs", "puredata"};
const std::vector<std::string> POWER_ORDER = {"off", "yield", "shell", "nohlt"};

namespace {

const Colour CONFIG_PAGE_COLORS[] = {{4095, 4095, 4095}, {4095, 2800, 0}, {4095, 0, 0},
                                     {0, 4095, 0},       {0, 0, 4095},    {3037, 200, 3825}};
constexpr long long CONFIG_PAGE_COLOR_COUNT = 6;

struct PowerColor {
    double r, g, b, bright;
};
PowerColor powerColor(const std::string &level) {
    if (level == "off") return {4095, 0, 0, 1.0};
    if (level == "yield") return {0, 4095, 0, 1.0};
    if (level == "shell") return {0, 0, 4095, 1.0};
    return {4095, 2800, 0, 1.0};  // nohlt
}

bool contains(const std::vector<std::string> &list, const std::string &x) {
    return std::find(list.begin(), list.end(), x) != list.end();
}

long long nowMs() { return static_cast<long long>(pyRound0(clock().time() * 1000)); }

// Python's // and % on ints (floor).
long long floorDiv(long long a, long long b) {
    long long q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}
long long floorMod(long long a, long long b) { return a - floorDiv(a, b) * b; }

void runCommand(const std::vector<std::string> &command) {
    std::string line;
    for (auto &a : command) line += (line.empty() ? "" : " ") + a;
    std::system((line + " &").c_str());
}

}  // namespace

std::function<void(const std::vector<std::string> &)> ui::popen = runCommand;

UserInterface::UserInterface(ControlHandler *controlhandler_) : controlhandler(controlhandler_) {
    encoder_pitch.start();  // start interrupt in a separate thread
    encoder_speed.start();
    now = nowMs();
    pitch_blink_timer = now;
    speed_amount = controlhandler->getStaticVal("speed");
    pitch_amount = controlhandler->getStaticVal("pitch");
    refreshFileHandlers();
    controlhandler->setInstrSelNumFiles(instrSelHandle().numFiles());
    time_pressed_pitch = now;
    time_pressed_speed = now;
    clearAllLEDs();
    led_dim = configSettings().ledDim();
    NLOG(log_, INFO, "LED dim %.2f", led_dim);
    nebio::led_set_dim(led_dim);
    applyLeds();
}

EncoderControlHandler *UserInterface::encoders() { return dynamic_cast<EncoderControlHandler *>(controlhandler); }

void UserInterface::update() {
    now = nowMs();
    draw_leds = now - led_draw_time >= LED_DRAW_MS;
    if (draw_leds) led_draw_time = now;
    if (!reload_flag) ledDriver.update();
    pitch_click.update();
    speed_click.update();
    delta_p = encoder_pitch.get_steps();
    delta_s = encoder_speed.get_steps();
    mode = controlhandler->mode();
    trackInputClip();
    if (now - web_request_time >= WEB_REQUEST_MS) {
        web_request_time = now;
        applyWebRequest();
    }
    bool shown = mode == "instr selector" && !led_dim_mode && !power_select_mode &&
                 controlhandler->getInstrSelBank() == "configsettings";
    if (shown != scripts_shown) {
        scripts_shown = shown;
        if (shown)
            script_fhandle->startPolling();
        else
            script_fhandle->stopPolling();
    }
    if (led_dim_mode) {
        updateLedDim();
        return;
    }
    if (power_select_mode) {
        updatePowerSelect();
        return;
    }

    if (mode == "secondary controls") {
        if (restoreDefaultsFlag) {
            animateRestoration();
        } else if (controlhandler->getEditFunctionFlag("reset")) {
            animateEditFunction("reset");
        } else {
            set_button_led("freeze", controlhandler->getAltLEDValue("freeze_alt").number());
            set_button_led("source", controlhandler->getAltLEDValue("source_alt").number());
            set_button_led("record", controlhandler->getAltLEDValue("record_alt").number());
            set_button_led("reset", controlhandler->getAltLEDValue("reset_alt").number());
            if (currentInstr == std::optional<std::string>("a_granularlooper"))
                setAltNextLed(controlhandler->getAltValue("file_alt"));
            else
                set_button_led("next", controlhandler->getAltLEDValue("file_alt").number());
        }
    } else if (mode == "instr selector") {
        displayInstrSel();
    } else {
        set_button_led("freeze", controlhandler->getLEDValue("freeze").number());
        set_button_led("source", controlhandler->getLEDValue("source").number());
        set_button_led("record", controlhandler->getLEDValue("record").number());
        set_button_led("next", controlhandler->getLEDValue("file").number());
        if (controlhandler->getEditFunctionFlag("reset")) {
            animateEditFunction("reset");
        } else if (controlhandler->getEditFunctionFlag("record")) {
            animateEditFunction("record");
        } else if (controlhandler->getEditFunctionFlag("source")) {
            animateEditFunction("source");
            long long tempidx = -1;
            const std::string &bank = controlhandler->currentBank;
            if (bank == "instr")
                tempidx = instr_fhandle->getIndex(controlhandler->currentInstr);
            else if (bank == "supercollider")
                tempidx = sc_fhandle->getIndex(controlhandler->currentInstr);
            else if (bank == "puredata")
                tempidx = puredata_fhandle->getIndex(controlhandler->currentInstr);
            else if (bank == "programs")
                tempidx = prog_fhandle->getIndex(controlhandler->currentInstr);
            else
                throw PyError("UnboundLocalError", "tempidx");
            if (tempidx < 0) throw PyError("TypeError", "setInstrSelIdx(None)");
            controlhandler->setInstrSelIdx(tempidx);
            controlhandler->setInstrSelBank(bank);
            reload_flag = true;
        } else if (controlhandler->writing_buffer) {
            animateBufferWrite();
        } else if (controlhandler->buffer_failure) {
            animateBufferFailure();
        } else {
            if (currentInstr == std::optional<std::string>("a_granularlooper")) {
                if (controlhandler->sizeStatusComm().getState() == I(0)) {
                    if (gt(controlhandler->eolComm().getState(), I(0)))
                        set_button_led("reset", 1.0);
                    else
                        set_button_led("reset", 0.0);
                } else {
                    set_button_led("reset", 1.0);
                }
            } else {
                Value state = controlhandler->getLEDValue("reset");
                if (state == Value::boolean(true) || state == I(1))
                    set_button_led("reset", 1.0);
                else
                    set_button_led("reset", 0.0);
            }
        }
    }

    update_speed(mode);
    update_pitch(mode);
    if (mode == "secondary controls") showInputClip();
}

// Every update, so an old clip never shows on entering secondary controls.
// A new controlhandler only takes the count over.
void UserInterface::trackInputClip() {
    int count = controlhandler->inputClipCount();
    if (clip_handler != controlhandler)
        clip_handler = controlhandler;
    else if (count != clip_count)
        clip_time = now;
    clip_count = count;
}

void UserInterface::showInputClip() {
    if (inputClipped()) {
        for (const char *name : {"speed_pos", "speed_neg", "pitch_pos", "pitch_neg"}) set_rgb(name, 4095, 0, 0, 1.0);
        clip_shown = true;
    } else if (clip_shown) {
        clip_shown = false;
        led_draw_time = -LED_DRAW_MS;
        // A rawencoder pitch is not redrawn in secondary controls.
        if (controlhandler->isRaw("pitch")) {
            set_rgb("pitch_pos", 4095, 4095, 4095, 0.0);
            set_rgb("pitch_neg", 4095, 4095, 4095, 0.0);
        }
    }
}

void UserInterface::clearAllLEDs() {
    set_rgb("pitch_pos", 4095, 4095, 4095, 0.0);
    set_rgb("pitch_neg", 4095, 4095, 4095, 0.0);
    set_rgb("speed_pos", 4095, 4095, 4095, 0.0);
    set_rgb("speed_neg", 4095, 4095, 4095, 0.0);
    set_button_led("reset", 0.0);
    set_button_led("record", 0.0);
    set_button_led("freeze", 0.0);
    set_button_led("source", 0.0);
    set_button_led("next", 0.0);
}

void UserInterface::displayInstrSel() {
    double values[5] = {0, 0, 0, 0, 0};
    bool blinkOn = (now & 500) > 250;
    const double low_bright = 0.3;
    FileList &f_handle = instrSelHandle();
    long long idx = controlhandler->getInstrSelIdx();
    long long offset = controlhandler->getInstrSelOffset();
    long long led = idx - offset;
    bool paged = &f_handle == script_fhandle.get();
    if (paged) {
        for (long long i = 0; i < 5; ++i) {
            if (offset + i < f_handle.numFiles()) {
                bool on = script_fhandle->state(offset + i) == scripts::ON;
                values[i] = on ? 1.0 : low_bright;
            }
        }
        if (led >= 0 && led <= 4 && !blinkOn) values[led] = 0.0;
    } else {
        for (long long i = 0; i < 5; ++i)
            if (i < f_handle.numFiles()) values[i] = low_bright;
        if (led >= 0 && led <= 4) values[led] = 1;
    }
    if (offset > 0 && !paged) {
        double val;
        if (blinkOn)
            val = idx == offset ? 1.0 : 0.0;  // bright blink
        else
            val = idx < offset ? 1.0 : low_bright;
        values[0] = val;
    }
    if (offset + 5 < f_handle.numFiles() && !paged) {
        double val;
        if (blinkOn)
            val = idx == offset + 4 ? 1.0 : 0.0;  // bright blink
        else
            val = idx > offset + 4 ? 1.0 : low_bright;
        values[4] = val;
    }
    set_button_led("record", values[0]);
    set_button_led("next", values[1]);
    set_button_led("source", values[2]);
    set_button_led("reset", values[3]);
    set_button_led("freeze", values[4]);
}

void UserInterface::animateEditFunction(const std::string &name) {
    if (controlhandler->getEditFunctionFlag(name)) {
        if (blink_counter < 5) {
            prev_blink = blink;
            blink = (now & 100) < 50;
            if (!blink && prev_blink) blink_counter += 1;
            set_button_led(name, blink ? 1 : 0);
        } else {
            controlhandler->clearEditFunctionFlag(name);
            blink_counter = 0;
            set_button_led(name, 0);
        }
    } else {
        prev_blink = blink;
        blink = false;
    }
}

void UserInterface::animateBufferWrite() {
    prev_blink = blink;
    blink = (now & 500) < 250;
    set_button_led("freeze", blink ? 1 : 0);
    set_button_led("record", blink ? 1 : 0);
}

void UserInterface::animateBufferFailure() {
    static const char *const kAll[] = {"record", "next", "source", "reset", "freeze"};
    prev_blink = blink;
    if (controlhandler->buffer_failure) {
        if (blink_counter < 10) {
            blink = (now & 250) < 125;
            if (blink) {
                if (!prev_blink) blink_counter += 1;
                for (auto *n : kAll) set_button_led(n, 1);
            } else {
                for (auto *n : kAll) set_button_led(n, 0);
            }
        } else {
            controlhandler->buffer_failure = false;
            blink_counter = 0;
            for (auto *n : kAll) set_button_led(n, 0);
        }
    } else {
        blink = false;
    }
}

void UserInterface::animateRestoration() {
    if (blink_counter < 4) {
        prev_blink = blink;
        blink = (now & 100) < 50;
        if (!blink && prev_blink) blink_counter += 1;
        for (const char *name : {"reset", "record", "next", "source", "freeze"}) set_button_led(name, blink ? 1 : 0);
    } else {
        restoreDefaultsFlag = false;
        blink_counter = 0;
        // "file" is no LED name (nebio.LedDriver ignores it): next keeps its value.
        for (const char *name : {"reset", "record", "file", "source", "freeze"}) set_button_led(name, 0);
    }
}

int UserInterface::clicked_pitch() {
    if (!pitch_click.fallingEdge()) return 0;
    if (!ignore_next_pitch_click) return 1;
    ignore_next_pitch_click = false;
    return 0;
}

int UserInterface::clicked_speed() {
    if (!speed_click.fallingEdge()) return 0;
    if (!ignore_next_speed_click) return 1;
    ignore_next_speed_click = false;
    return 0;
}

int UserInterface::get_delta(const std::string &name) const {
    if (name == "speed") return delta_s;
    if (name == "pitch") return delta_p;
    throw PyError("TypeError", "get_delta(" + name + ") is None");
}

void UserInterface::set_speed_amount() {
    speed_amount = controlhandler->getStaticVal("speed");
    int inc = get_delta("speed");
    if (speed_click.state()) inc = 0;
    if (speed_delay == -1) {
        if (inc != 0) {
            int direction = inc > 0 ? 1 : -1;
            // the first step after a direction change is ignored
            if (speed_inc_dir == direction) speed_amount = add(speed_amount, F(0.001 * inc * inc * inc));
            speed_inc_dir = direction;
        }
    } else {
        if (now > speed_delay) speed_delay = -1;
    }
    if (gt(speed_amount, F(1.0)))
        speed_amount = F(1.0);
    else if (lt(speed_amount, F(0.0)))
        speed_amount = F(0.0);
    if (clicked_speed() == 1) {
        speed_delay = now + encoder_delay_time;
        if (gt(speed_amount, F(0.62)) && lt(speed_amount, F(0.63)))
            speed_amount = F(.375);
        else
            speed_amount = F(.625);
    }
    controlhandler->setValue("speed", speed_amount);
}

void UserInterface::set_alt_speed_amount() {
    alt_speed_amount = controlhandler->getAltValue("speed_alt");
    int inc = get_delta("speed");
    // one step per reading, however fast it is turned
    if (inc != 0) alt_speed_amount = add(alt_speed_amount, I(inc > 0 ? 1 : -1));
    if (gt(alt_speed_amount, I(32)))
        alt_speed_amount = I(32);
    else if (lt(alt_speed_amount, I(0)))
        alt_speed_amount = I(0);
    if (clicked_speed() == 1) alt_speed_amount = I(23);  // 23/32 = 0 dB input gain
    controlhandler->setAltValue("speed_alt", alt_speed_amount);
}

EncoderPages *UserInterface::pagedEncoder(const std::string &name, const std::string &mode_) {
    if (!contains(ENGINE_MODES, mode_)) return nullptr;
    auto *enc = encoders();
    return enc ? enc->encoderPages(name) : nullptr;
}

// Turns like set_pitch_amount; a click shows the next page.
void UserInterface::updatePagedEncoder(const std::string &name) {
    auto &enc = *encoders();
    int inc = get_delta(name);
    bool pressed;
    long long since;
    int clicked;
    if (name == "speed") {
        pressed = speed_click.state();
        since = time_pressed_speed;
        clicked = clicked_speed();
    } else {
        pressed = pitch_click.state();
        since = time_pressed_pitch;
        clicked = clicked_pitch();
    }
    if (enc.cvAssignActive()) {
        if (inc != 0) enc.setCvOn(name, inc > 0);
        if (clicked == 1) enc.nextPage(name);
        return;
    }
    if (inc != 0 && !pressed) {
        int direction = inc > 0 ? 1 : -1;
        if (page_inc_dir[name] == direction) enc.pageStep(name, I(static_cast<long long>(inc) * inc * inc));
        page_inc_dir[name] = direction;
    } else if (inc != 0 && now >= page_jump_delay[name]) {
        int direction = inc > 0 ? 1 : -1;
        if (page_inc_dir[name] == direction) {
            enc.pageJump(name, I(static_cast<long long>(inc) * inc * inc));
            page_jump_delay[name] = now + PAGE_JUMP_DELAY_MS;
            if (name == "speed") {
                ignore_next_speed_click = true;
                speed_turned_held = true;
            } else {
                ignore_next_pitch_click = true;
            }
        }
        page_inc_dir[name] = direction;
    }
    if (clicked == 1 && now - since < 1000) enc.nextPage(name);
}

// The value as pitch shows it; the dark LED pulses in the page colour.
void UserInterface::drawPageLeds(const std::string &name, EncoderPages &pages) {
    auto &enc = *encoders();
    long long index = static_cast<long long>(pages.current);
    if (enc.cvAssignActive()) {
        // White: the CV goes to the page shown. Dark (page colour pulsing): not.
        Colour colour{0, 0, 0};
        double bright = 0.0;
        if (pages.candidateShown()) {
            colour = {4095, 4095, 4095};
            bright = CHOOSE_BRIGHT;
        } else if (pages.marked(index).truthy()) {
            colour = pages.colour(index);
            bright = pulse(I(now));
        }
        set_rgb(name + "_neg", colour[0], colour[1], colour[2], bright);
        set_rgb(name + "_pos", colour[0], colour[1], colour[2], bright);
        return;
    }
    Value value = pages.withCV(pages.page(), enc.encoderCV(name));
    auto [neg_color, neg_bright, pos_color, pos_bright] = pitchLeds(roundTo(value, 4));
    if (pages.marked(index).truthy()) {
        Colour c = pages.colour(index);
        nebio::Color page{static_cast<double>(c[0]), static_cast<double>(c[1]), static_cast<double>(c[2])};
        double dim = pulse(I(now));
        if (neg_bright == 0.0) {
            neg_color = page;
            neg_bright = dim;
        }
        if (pos_bright == 0.0) {
            pos_color = page;
            pos_bright = dim;
        }
    }
    set_rgb(name + "_neg", neg_color.red(), neg_color.green(), neg_color.blue(), neg_bright);
    set_rgb(name + "_pos", pos_color.red(), pos_color.green(), pos_color.blue(), pos_bright);
}

void UserInterface::set_speed_leds(const std::string &mode_) {
    if (auto *pages = pagedEncoder("speed", mode_)) {
        drawPageLeds("speed", *pages);
    } else if (contains(ENGINE_MODES, mode_)) {
        auto speed = encoders()->playbackSpeed();
        if (!speed) {
            set_rgb("speed_neg", 0, 0, 0, 0.0);
            set_rgb("speed_pos", 0, 0, 0, 0.0);
        } else {
            auto [color_neg, neg_bright, color_pos, pos_bright] = speedFactorLeds(*speed);
            set_rgb("speed_neg", color_neg.red(), color_neg.green(), color_neg.blue(), neg_bright);
            set_rgb("speed_pos", color_pos.red(), color_pos.green(), color_pos.blue(), pos_bright);
        }
    } else if (mode_ == "normal") {
        nebio::Color red{4095, 0, 0};  // octave 0 / record
        double speed_amt = controlhandler->channel("speed").curVal.number();
        double translated_speed = speed_amt * 8.0 - 4.0;
        auto [color_neg, neg_bright, color_pos, pos_bright] = speedFactorLeds(translated_speed);
        if (currentInstr == std::optional<std::string>("a_granularlooper")) {
            if (controlhandler->channel("record").curVal == I(1) && controlhandler->altChannel("record_alt").curVal == I(0)) {
                color_neg = red;
                color_pos = red;
                neg_bright = 1.0;
                pos_bright = 1.0;
            }
        }
        set_rgb("speed_neg", color_neg.red(), color_neg.green(), color_neg.blue(), neg_bright);
        set_rgb("speed_pos", color_pos.red(), color_pos.green(), color_pos.blue(), pos_bright);
    } else if (mode_ == "secondary controls") {
        Value speed_ticks = controlhandler->getAltValue("speed_alt");
        double speed_amt = speed_ticks.number() / 32.0;
        double pos_bright = (speed_amt - 0.5) * 2.0;
        double neg_bright = ((1.0 - speed_amt) - 0.5) * 2.0;
        if (pos_bright < 0) pos_bright = 0;
        if (neg_bright < 0) neg_bright = 0;
        nebio::Color tempc = speed_ticks.number() == 23 ? nebio::Color{0, 4095, 0} : nebio::Color{3037, 200, 3825};
        set_rgb("speed_neg", tempc.red(), tempc.green(), tempc.blue(), neg_bright);
        set_rgb("speed_pos", tempc.red(), tempc.green(), tempc.blue(), pos_bright);
    } else if (mode_ == "instr selector") {
        nebio::Color tempc{0, 4095, 0};
        std::string bank = controlhandler->getInstrSelBank();
        if (bank == "instr") {
            set_rgb("speed_neg", tempc.red(), tempc.green(), tempc.blue(), 1.0);
            set_rgb("speed_pos", tempc.red(), tempc.green(), tempc.blue(), 1.0);
        } else if (bank == "supercollider") {
            set_rgb("speed_neg", tempc.red(), tempc.green(), tempc.blue(), 1.0);
            set_rgb("speed_pos", tempc.red(), tempc.green(), tempc.blue(), 0.0);
        } else if (bank == "puredata") {
            set_rgb("speed_neg", tempc.red(), tempc.green(), tempc.blue(), 0.0);
            set_rgb("speed_pos", tempc.red(), tempc.green(), tempc.blue(), 1.0);
        } else if (bank == "programs") {
            set_rgb("speed_neg", 0, 0, 0, 0.0);
            set_rgb("speed_pos", 0, 0, 0, 0.0);
        } else if (bank == "configsettings") {
            tempc = {4095, 1200, 0};  // orange: not an instrument page
            set_rgb("speed_neg", tempc.red(), tempc.green(), tempc.blue(), 1.0);
            set_rgb("speed_pos", tempc.red(), tempc.green(), tempc.blue(), 1.0);
        }
    }
}

void UserInterface::update_speed(const std::string &mode_) {
    if (mode_ == "normal" || mode_ == "puredata" || mode_ == "supercollider" || mode_ == "programs") {
        if (speed_click.risingEdge()) {
            time_pressed_speed = now;
            speed_turned_held = false;
        }
        if (speed_click.state() && now - time_pressed_speed > 1500 && !speed_turned_held) {
            ignore_next_speed_click = true;
            controlhandler->enterInstrSelMode();
        }
        if (pagedEncoder("speed", mode_))
            updatePagedEncoder("speed");
        else if (!controlhandler->isRaw("speed"))
            set_speed_amount();
    } else if (mode_ == "secondary controls") {
        set_alt_speed_amount();
    } else if (mode_ == "instr selector") {
        // Set the bank
        std::string cur_bank = controlhandler->getInstrSelBank();
        int inc = get_delta("speed");
        const int thresh = 8;
        bank_shift_counter += inc;
        if (bank_shift_counter > thresh)
            bank_shift_counter = thresh;
        else if (bank_shift_counter < -1 * thresh)
            bank_shift_counter = -1 * thresh;
        if (bank_shift_counter >= thresh || bank_shift_counter <= -1 * thresh) {
            bank_shift_counter = 0;
            long long n = static_cast<long long>(BANKS.size());
            auto at = std::find(BANKS.begin(), BANKS.end(), cur_bank);
            long long start = at == BANKS.end() ? 0 : at - BANKS.begin();
            for (long long step = 1; step < n; ++step) {
                const std::string &bank = BANKS[static_cast<size_t>((start + step) % n)];
                FileList &f_handle = bankHandle(bank);
                if (f_handle.numFiles() > 0) {
                    setInstrSelBank(bank, f_handle);
                    break;
                }
            }
        }
        if (clicked_speed() == 1) {
            NLOG(log_, DEBUG, "Clicked Speed from Instr Sel");
            if (controlhandler->getInstrSelIdx() < instrSelHandle().numFiles()) {
                if (controlhandler->getInstrSelBank() == "configsettings") {
                    long long idx = controlhandler->getInstrSelIdx();
                    auto ui_mode = script_fhandle->uiMode(idx);
                    auto &cs = configSettings();
                    if (ui_mode == std::optional<std::string>("wifi")) {
                        cs.setWifiOn(!cs.wifiOn());
                        script_fhandle->refresh();
                        controlhandler->enterNormalMode();
                    } else if (ui_mode == std::optional<std::string>("no_pwm")) {
                        cs.setNoPwm(!cs.noPwm());
                        applyLeds();
                        script_fhandle->refresh();
                        controlhandler->enterNormalMode();
                    } else if (ui_mode == std::optional<std::string>("led_stagger")) {
                        cs.setLedStagger(!cs.ledStagger());
                        applyLeds();
                        script_fhandle->refresh();
                        controlhandler->enterNormalMode();
                    } else if (ui_mode == std::optional<std::string>("services_quiet")) {
                        cs.setServicesQuiet(!cs.servicesQuiet());
                        script_fhandle->refresh();
                        controlhandler->enterNormalMode();
                    } else if (ui_mode == std::optional<std::string>("gate_interrupts")) {
                        cs.setGateInterrupts(!cs.gateInterrupts());
                        applyGates();
                        script_fhandle->refresh();
                        controlhandler->enterNormalMode();
                    } else if (ui_mode == std::optional<std::string>("nebio_fast_gpio")) {
                        cs.setNebioFastGpio(!cs.nebioFastGpio());
                        applyFastGpio();
                        script_fhandle->refresh();
                        controlhandler->enterNormalMode();
                    } else if (ui_mode == std::optional<std::string>("led_dim")) {
                        led_dim_mode = true;
                    } else if (ui_mode == std::optional<std::string>("power_regulator")) {
                        power_select_mode = true;
                        auto it = std::find(POWER_ORDER.begin(), POWER_ORDER.end(), cs.powerRegulator());
                        if (it == POWER_ORDER.end()) throw PyError("ValueError", "not in POWER_ORDER");
                        power_select = static_cast<int>(it - POWER_ORDER.begin());
                        power_select_acc = 0;
                    } else if (ui_mode == std::optional<std::string>("restart_nebulae")) {
                        restartNebulae("the configsettings page");
                    } else {
                        script_fhandle->run(idx);
                        controlhandler->enterNormalMode();
                    }
                } else {
                    reload_flag = true;
                }
            }
        }
    }
    if (draw_leds && !(contains(ENGINE_MODES, mode_) && controlhandler->isRaw("speed"))) set_speed_leds(mode_);
}

void UserInterface::updateLedDim() {
    int inc = get_delta("speed");
    if (inc != 0) {
        led_dim = std::min(1.0, std::max(0.0, pyRound(led_dim + LED_DIM_STEP * inc, 2)));
        nebio::led_set_dim(led_dim);
    }
    if (draw_leds) {
        for (const char *name : {"speed_pos", "speed_neg", "pitch_pos", "pitch_neg"}) set_rgb(name, 4095, 4095, 4095, 1.0);
        for (const char *name : {"record", "next", "source", "reset", "freeze"}) set_button_led(name, 1.0);
    }
    if (clicked_speed() == 1 || clicked_pitch() == 1) {
        led_dim_mode = false;
        configSettings().setLedDim(F(led_dim));
        clearAllLEDs();
        led_draw_time = -LED_DRAW_MS;
        controlhandler->enterNormalMode();
    }
}

void UserInterface::applyLeds() {
    nebio::led_set_no_pwm(configSettings().noPwm());
    nebio::led_set_stagger(configSettings().ledStagger());
}

void UserInterface::applyGates() {
    nebio::set_gate_interrupts(configSettings().gateInterrupts(), configSettings().gateHoldoffMs());
}

void UserInterface::applyFastGpio() {
    bool on = nebio::set_fast_gpio(configSettings().nebioFastGpio());
    if (configSettings().nebioFastGpio() && !on) NLOG(log_, WARNING, "nebio fast GPIO refused (self-check), using libgpiod");
}

void UserInterface::applyWebRequest() {
    config::Request request = config::takeRequest();
    if (request.empty()) return;
    std::string text;
    for (auto &[k, v] : request) text += (text.empty() ? "" : ", ") + k + ": " + pyStr(v);
    NLOG(log_, INFO, "Config from the web page: {%s}", text.c_str());
    auto has = [&](const std::string &key) { return request.count(key) > 0; };
    auto get = [&](const std::string &key) { return has(key) ? request.at(key) : Value(); };
    auto &cs = configSettings();
    if (has("led_dim")) {
        led_dim = request.at("led_dim").number();
        nebio::led_set_dim(led_dim);
        cs.setLedDim(request.at("led_dim"));
    }
    if (has("no_pwm")) cs.setNoPwm(request.at("no_pwm").truthy());
    if (has("led_stagger")) cs.setLedStagger(request.at("led_stagger").truthy());
    applyLeds();
    if (has("services_quiet")) cs.setServicesQuiet(request.at("services_quiet").truthy());
    if (std::any_of(config::NEBIO_RATES.begin(), config::NEBIO_RATES.end(), has)) {
        auto [scan, digital, adc] = cs.setNebioRates(get("nebio_scan_hz"), get("nebio_digital_hz"), get("nebio_adc_hz"));
        nebio::set_input_rates(I(scan), I(digital), I(adc));
    }
    if (has("gate_interrupts") || has("gate_holdoff_ms")) {
        if (has("gate_interrupts")) cs.setGateInterrupts(request.at("gate_interrupts").truthy());
        if (has("gate_holdoff_ms")) cs.setGateHoldoffMs(request.at("gate_holdoff_ms"));
        applyGates();
    }
    if (has("nebio_fast_gpio")) {
        cs.setNebioFastGpio(request.at("nebio_fast_gpio").truthy());
        applyFastGpio();
    }
    bool restart = has("power_regulator") && cs.setPowerRegulator(pyStr(request.at("power_regulator")));
    // Last: off cuts the page's own connection.
    if (has("wifi")) cs.setWifiOn(request.at("wifi").truthy());
    if (script_fhandle) script_fhandle->refresh();
    if (restart) {
        NLOG(log_, INFO, "Power regulator %s: restarting the Pi (nohlt)", pyStr(request.at("power_regulator")).c_str());
        controlhandler->saveInstrument();
        ui::popen({"systemctl", "reboot"});
    } else if (get("restart") == Value::str("nebulae")) {
        restartNebulae("the web page");
    }
}

// For a jammed instrument: it comes back after the restart (bootinstr.txt).
void UserInterface::restartNebulae(const std::string &source) {
    NLOG(log_, INFO, "Restart from %s: saving the instrument, restarting Nebulae", source.c_str());
    controlhandler->saveInstrument();
    // --no-block: systemctl is in Nebulae's own cgroup and is stopped with it.
    ui::popen({"systemctl", "--no-block", "restart", "nebulae.service"});
}

// Speed click sets it, pitch click cancels.
void UserInterface::updatePowerSelect() {
    power_select_acc += get_delta("speed");
    if (power_select_acc >= POWER_STEPS) {
        power_select = std::min(static_cast<int>(POWER_ORDER.size()) - 1, power_select + 1);
        power_select_acc = 0;
    } else if (power_select_acc <= -POWER_STEPS) {
        power_select = std::max(0, power_select - 1);
        power_select_acc = 0;
    }
    const std::string &level = POWER_ORDER[static_cast<size_t>(power_select)];
    if (draw_leds) {
        auto c = powerColor(level);
        for (const char *name : {"speed_pos", "speed_neg"}) set_rgb(name, c.r, c.g, c.b, c.bright);
        for (const char *name : {"pitch_pos", "pitch_neg"}) set_rgb(name, 4095, 4095, 4095, 0.0);
        for (const char *name : {"record", "next", "source", "reset", "freeze"}) set_button_led(name, 0.0);
    }
    bool set_it = clicked_speed() == 1;
    if (set_it || clicked_pitch() == 1) {
        power_select_mode = false;
        bool restart = set_it && configSettings().setPowerRegulator(level);
        clearAllLEDs();
        led_draw_time = -LED_DRAW_MS;
        controlhandler->enterNormalMode();
        if (restart) {
            NLOG(log_, INFO, "Power regulator %s: restarting the Pi (nohlt)", level.c_str());
            controlhandler->saveInstrument();
            ui::popen({"systemctl", "reboot"});
        }
    }
}

// Each bank gets back the slot it had when it was left.
void UserInterface::setInstrSelBank(const std::string &bank, FileList &f_handle) {
    long long numfiles = f_handle.numFiles();
    long long idx = controlhandler->getInstrSelIdx();
    long long offset = controlhandler->getInstrSelOffset();
    instr_sel_saved[controlhandler->getInstrSelBank()] = {idx, offset};
    auto saved = instr_sel_saved.find(bank);
    if (saved != instr_sel_saved.end()) std::tie(idx, offset) = saved->second;
    if (idx >= numfiles) {
        idx = 0;
        offset = 0;
    }
    if (&f_handle == script_fhandle.get()) {
        long long last_page = std::max(0LL, floorDiv(numfiles - 1, CONFIG_PAGE_SIZE));
        offset = std::min(floorDiv(offset, CONFIG_PAGE_SIZE), last_page) * CONFIG_PAGE_SIZE;
        config_page_acc = 0;
    } else {
        offset = std::min(offset, std::max(0LL, numfiles - 5));
    }
    controlhandler->setInstrSelBank(bank);
    controlhandler->setInstrSelNumFiles(numfiles);
    controlhandler->setInstrSelIdx(idx);
    controlhandler->setInstrSelOffset(offset);
}

void UserInterface::set_pitch_amount() {
    pitch_amount = controlhandler->getStaticVal("pitch");
    int inc = get_delta("pitch");
    double inc_size = 0.001;
    if (pitch_click.state()) inc_size = 0.2;
    if (pitch_delay == -1) {
        if (inc > 0) {
            if (pitch_inc_dir == 1) {
                if (inc_size == 0.2) {
                    ignore_next_pitch_click = true;
                    pitch_delay = now + 125;
                }
                pitch_amount = add(pitch_amount, F(inc_size * inc * inc * inc));
                pitch_inc_dir = 1;
            } else {
                pitch_inc_dir = 1;
            }
        } else if (inc < 0) {
            if (pitch_inc_dir == -1) {
                if (inc_size == 0.2) {
                    ignore_next_pitch_click = true;
                    pitch_delay = now + 125;
                }
                pitch_amount = sub(pitch_amount, F(inc_size * (-1 * inc) * (-1 * inc) * (-1 * inc)));
                pitch_inc_dir = -1;
            } else {
                pitch_inc_dir = -1;
            }
        }
    } else {
        if (now > pitch_delay) pitch_delay = -1;
    }
    if (gt(pitch_amount, F(1.0)))
        pitch_amount = F(1.0);
    else if (lt(pitch_amount, I(0)))
        pitch_amount = F(0.0);
    if (clicked_pitch() == 1) {
        pitch_delay = now + encoder_delay_time;
        pitch_amount = F(0.60);
    }
    controlhandler->setValue("pitch", pitch_amount);
}

void UserInterface::set_alt_pitch_amount() {
    alt_pitch_amount = controlhandler->getAltStaticVal("pitch_alt");
    int inc = get_delta("pitch");
    if (inc > 0)
        alt_pitch_amount = add(alt_pitch_amount, F(0.002 * inc));
    else if (inc < 0)
        alt_pitch_amount = sub(alt_pitch_amount, F(0.002 * (-1 * inc)));
    if (pitch_click.state()) inc = 0;
    if (pitch_delay == -1) {
        if (inc > 0) {
            if (pitch_inc_dir == 1) alt_pitch_amount = add(alt_pitch_amount, F(0.001 * inc * inc * inc));
            pitch_inc_dir = 1;
        } else if (inc < 0) {
            if (pitch_inc_dir == -1)
                alt_pitch_amount = sub(alt_pitch_amount, F(0.001 * (-1 * inc) * (-1 * inc) * (-1 * inc)));
            pitch_inc_dir = -1;
        }
    } else {
        if (now > pitch_delay) pitch_delay = -1;
    }
    if (gt(alt_pitch_amount, F(1.0))) {
        pitch_blink_anim_flag = true;
        pitch_blink_timer = now;
        alt_pitch_amount = F(1.0);
    } else if (lt(alt_pitch_amount, I(0))) {
        pitch_blink_anim_flag = true;
        pitch_blink_timer = now;
        alt_pitch_amount = F(0.0);
    }
    controlhandler->setAltValue("pitch_alt", alt_pitch_amount);
}

void UserInterface::set_pitch_leds(const std::string &mode_) {
    if (auto *pages = pagedEncoder("pitch", mode_)) {
        drawPageLeds("pitch", *pages);
        return;
    }
    nebio::Color purple{511, 0, 4095};  // octave 5 (5V)
    if (mode_ == "normal" || mode_ == "puredata" || mode_ == "supercollider" || mode_ == "programs") {
        auto [neg_color, neg_bright, pos_color, pos_bright] = pitchLeds(roundTo(controlhandler->getValue("pitch"), 4));
        set_rgb("pitch_neg", neg_color.red(), neg_color.green(), neg_color.blue(), neg_bright);
        set_rgb("pitch_pos", pos_color.red(), pos_color.green(), pos_color.blue(), pos_bright);
    } else if (mode_ == "secondary controls") {
        nebio::Color tempc = purple;
        double amt = roundTo(controlhandler->getAltValue("pitch_alt"), 3).number();
        double pos_bright = (amt - 0.5) * 2.0;
        double neg_bright = ((1.0 - amt) - 0.5) * 2.0;
        if (pos_bright < 0.0)
            pos_bright = 0.0;
        else if (pos_bright > 1.0)
            pos_bright = 1.0;
        if (neg_bright < 0.0)
            neg_bright = 0.0;
        else if (neg_bright > 1.0)
            neg_bright = 1.0;
        bool blinkOn = (now & 150) > 75;
        if (amt < 0.001 && pitch_blink_anim_flag) {
            if (blinkOn) {
                neg_bright = 1.0;
            } else {
                neg_bright = 0.0;
                if (now - pitch_blink_timer > 450) pitch_blink_anim_flag = false;
            }
        }
        if (amt > 0.99 && pitch_blink_anim_flag) {
            if (blinkOn) {
                pos_bright = 1.0;
            } else {
                pos_bright = 0.0;
                if (now - pitch_blink_timer > 450) pitch_blink_anim_flag = false;
            }
        }
        set_rgb("pitch_neg", tempc.red(), tempc.green(), tempc.blue(), neg_bright);
        set_rgb("pitch_pos", tempc.red(), tempc.green(), tempc.blue(), pos_bright);
    } else if (mode_ == "instr selector") {
        if (&instrSelHandle() == script_fhandle.get()) {
            long long page = floorDiv(controlhandler->getInstrSelOffset(), CONFIG_PAGE_SIZE);
            const Colour &c = CONFIG_PAGE_COLORS[floorMod(floorDiv(page, 2), CONFIG_PAGE_COLOR_COUNT)];
            bool first = floorMod(page, 2) == 0;
            set_rgb("pitch_pos", c[0], c[1], c[2], first ? 1.0 : 0.0);
            set_rgb("pitch_neg", c[0], c[1], c[2], first ? 0.0 : 1.0);
            return;
        }
        nebio::Color tempc{0, 4095, 0};
        set_rgb("pitch_neg", tempc.red(), tempc.green(), tempc.blue(), 1.0);
        set_rgb("pitch_pos", tempc.red(), tempc.green(), tempc.blue(), 1.0);
    }
}

// A playback speed as the granular looper shows it: right LED forward, left
// backward; white 1/8, orange 1/4, yellow 1/2, blue 1, green 2, purple 4,
// full on those speeds, blended between them.
std::tuple<nebio::Color, double, nebio::Color, double> UserInterface::speedFactorLeds(double translated_speed) {
    nebio::Color white{4095, 4095, 4095};
    nebio::Color orange{4095, 1100, 0};  // octave 1 (1V)
    nebio::Color yellow{4095, 3395, 0};  // octave 2 (2V)
    nebio::Color blue{0, 0, 4095};       // octave 3 (3V original pitch)
    nebio::Color green{0, 4095, 0};      // octave 4 (4V)
    nebio::Color purple{511, 0, 4095};   // octave 5 (5V)
    const nebio::Color colororder[6] = {white, orange, yellow, blue, green, purple};
    const double factors[6] = {0.125, 0.25, 0.5, 1.0, 2.0, 4.0};
    nebio::Color color_pos = white, color_neg = white;
    double speed_pos_bright, speed_neg_bright;
    if (translated_speed > 0) {
        speed_pos_bright = 1.0;
        speed_neg_bright = 0.0;
    } else {
        speed_pos_bright = 0.0;
        speed_neg_bright = 1.0;
    }
    speed_pos_bright *= 0.33;
    speed_neg_bright *= 0.33;
    int highest_factor = 0;
    double abs_speed = std::fabs(translated_speed);
    if (abs_speed < factors[0])
        highest_factor = 0;
    else if (abs_speed < factors[1])
        highest_factor = 1;
    else if (abs_speed < factors[2])
        highest_factor = 2;
    else if (abs_speed < factors[3])
        highest_factor = 3;
    else if (abs_speed < factors[4])
        highest_factor = 4;
    else if (abs_speed < factors[5])
        highest_factor = 5;

    if (highest_factor < 1) {
        double scalar = abs_speed / factors[0];
        color_pos = colororder[0];
        color_neg = colororder[0];
        if (translated_speed < 0)
            speed_neg_bright = scalar * 0.33;
        else
            speed_pos_bright = scalar * 0.33;
    } else {
        double scalarRange = factors[highest_factor] / 2.0;
        double scalar = (abs_speed - factors[highest_factor - 1]) / scalarRange;
        nebio::Color newcolor = blendColor(colororder[highest_factor - 1], colororder[highest_factor], scalar);
        color_pos = newcolor;
        color_neg = newcolor;
    }
    for (int idx = 0; idx < 6; ++idx) {
        double factor = factors[idx];
        if (std::fabs(translated_speed) > factor - 0.0075 && std::fabs(translated_speed) < factor + 0.0075) {
            if (translated_speed > 0) {
                color_pos = colororder[idx];
                speed_pos_bright = 1.0;
            } else {
                color_neg = colororder[idx];
                speed_neg_bright = 1.0;
            }
        }
    }
    if (translated_speed == 0) {
        speed_pos_bright = 0;
        speed_neg_bright = 0;
    }
    if (speed_pos_bright < 0) speed_pos_bright = 0;
    if (speed_neg_bright < 0) speed_neg_bright = 0;
    return {color_neg, speed_neg_bright, color_pos, speed_pos_bright};
}

// Pitch input 0-1.0 neg | 1.0-4.0 pos.
std::tuple<nebio::Color, double, nebio::Color, double> UserInterface::pitchLeds(const Value &pitchValue) {
    double pitch_amt = pitchValue.number();
    nebio::Color white{4095, 4095, 4095};
    nebio::Color orange{4095, 1100, 0};  // octave 1 (1V)
    nebio::Color yellow{4095, 3395, 0};  // octave 2 (2V)
    nebio::Color blue{0, 0, 4095};       // octave 3 (3V original pitch)
    nebio::Color green{0, 4095, 0};      // octave 4 (4V)
    nebio::Color purple{511, 0, 4095};   // octave 5 (5V)
    const nebio::Color colororder[6] = {white, orange, yellow, blue, green, purple};
    const double octaves[6] = {0.0, 0.2, 0.4, 0.6, 0.8, 1.0};
    const double original_pitch = 0.6;
    const double tolerance = 0.001;
    nebio::Color neg_color = white, pos_color = white;
    double pitch_neg_bright = 0.0, pitch_pos_bright = 0.0;
    if (pitch_amt > original_pitch + tolerance) {
        // blending upward
        if (pitch_amt > octaves[5]) {
            double scalar = (pitch_amt - octaves[5]) * 5.00;
            pos_color = blendColor(colororder[5], colororder[0], scalar);
        } else if (pitch_amt > octaves[4]) {
            double scalar = (pitch_amt - octaves[4]) * 5.00;  // green to purple
            pos_color = blendColor(colororder[4], colororder[5], scalar);
        } else {
            double scalar = (pitch_amt - octaves[3]) * 5.00;
            pos_color = blendColor(colororder[3], colororder[4], scalar);
        }
        neg_color = white;
        pitch_pos_bright = 0.33;
        pitch_neg_bright = 0.0;
    } else if (pitch_amt < original_pitch - tolerance) {
        if (pitch_amt < octaves[1]) {
            double scalar = (pitch_amt - octaves[0]) * 5.0;
            neg_color = blendColor(colororder[0], colororder[1], scalar);
        } else if (pitch_amt < octaves[2]) {
            double scalar = (pitch_amt - octaves[1]) * 5.0;
            neg_color = blendColor(colororder[1], colororder[2], scalar);
        } else if (pitch_amt < octaves[3]) {
            double scalar = (pitch_amt - octaves[2]) * 5.0;
            neg_color = blendColor(colororder[2], colororder[3], scalar);
        }
        pos_color = white;
        pitch_pos_bright = 0.0;
        pitch_neg_bright = 0.33;
    }
    for (int idx = 0; idx < 6; ++idx) {
        double octave = octaves[idx];
        if (pitch_amt >= octave - tolerance && pitch_amt <= octave + tolerance) {
            if (octave < 0.6) {
                pitch_neg_bright = 1.0;
                neg_color = colororder[idx];
            } else if (octave > 0.6) {
                pitch_pos_bright = 1.0;
                pos_color = colororder[idx];
            } else {
                pitch_pos_bright = 1.0;
                pitch_neg_bright = 1.0;
                pos_color = colororder[idx];
                neg_color = colororder[idx];
            }
        }
    }
    return {neg_color, pitch_neg_bright, pos_color, pitch_pos_bright};
}

void UserInterface::turnConfigPage() {
    long long pages = std::max(1LL, -floorDiv(-script_fhandle->numFiles(), CONFIG_PAGE_SIZE));
    config_page_acc += get_delta("pitch");
    long long page = floorDiv(controlhandler->getInstrSelOffset(), CONFIG_PAGE_SIZE);
    // int(acc / steps): toward zero
    long long turned = static_cast<long long>(static_cast<double>(config_page_acc) / CONFIG_PAGE_STEPS);
    config_page_acc -= turned * CONFIG_PAGE_STEPS;
    page = std::min(std::max(page + turned, 0LL), pages - 1);
    if ((page == 0 && config_page_acc < 0) || (page == pages - 1 && config_page_acc > 0)) config_page_acc = 0;
    controlhandler->setInstrSelOffset(page * CONFIG_PAGE_SIZE);
}

void UserInterface::update_pitch(const std::string &mode_) {
    if (mode_ == "normal" || mode_ == "puredata" || mode_ == "supercollider" || mode_ == "programs") {
        if (pitch_click.risingEdge()) time_pressed_pitch = now;
        if (pagedEncoder("pitch", mode_))
            updatePagedEncoder("pitch");
        else if (!controlhandler->isRaw("pitch"))
            set_pitch_amount();
    } else if (mode_ == "secondary controls") {
        if (!controlhandler->isRaw("pitch")) set_alt_pitch_amount();
        if (pitch_click.risingEdge()) {
            restoreDefaultsFlag = true;
            controlhandler->restoreAltToDefault();
        }
    } else if (mode_ == "instr selector") {
        FileList &f_handle = instrSelHandle();
        if (&f_handle == script_fhandle.get()) {
            turnConfigPage();
        } else if (f_handle.numFiles() <= 5) {
            // offset stays
        } else {
            long long offset = controlhandler->getInstrSelOffset();
            int inc = get_delta("pitch");
            offset += inc;
            if (offset >= f_handle.numFiles() - 5) offset = f_handle.numFiles() - 5;
            if (offset < 0) offset = 0;
            controlhandler->setInstrSelOffset(offset);
        }
    }
    if (mode_ == "instr selector") {
        if (clicked_pitch()) controlhandler->enterNormalMode();
    }
    if (draw_leds && !((contains(ENGINE_MODES, mode_) || mode_ == "secondary controls") && controlhandler->isRaw("pitch")))
        set_pitch_leds(mode_);
}

void UserInterface::cleanup() {
    encoder_pitch.stop();
    encoder_speed.stop();
    ledDriver.cleanup();
}

void UserInterface::setAltNextLed(const Value &modeValue) {
    const double fade_inc = 0.009;
    if (modeValue == I(0)) {
        alt_file_bright += fade_inc;
        if (alt_file_bright > 1.0) alt_file_bright = 0.0;
    } else if (modeValue == I(1)) {
        alt_file_bright -= fade_inc;
        if (alt_file_bright < 0.0) alt_file_bright = 1.0;
    } else if (modeValue == I(2)) {
        alt_file_cnt += fade_inc;
        if (alt_file_cnt > 0.2) {
            alt_file_cnt = 0.0;
            alt_file_bright = random().random();
        }
    }
    set_button_led("next", alt_file_bright);
}

FileList &UserInterface::bankHandle(const std::string &bank) {
    if (bank == "supercollider") return *sc_fhandle;
    if (bank == "puredata") return *puredata_fhandle;
    if (bank == "programs") return *prog_fhandle;
    if (bank == "configsettings") return *script_fhandle;
    return *instr_fhandle;
}

std::string UserInterface::getNewInstr() {
    long long idx = controlhandler->getInstrSelIdx();
    std::string bank = controlhandler->getInstrSelBank();
    FileHandler *f = nullptr;
    if (bank == "instr")
        f = instr_fhandle.get();
    else if (bank == "supercollider")
        f = sc_fhandle.get();
    else if (bank == "puredata")
        f = puredata_fhandle.get();
    else if (bank == "programs")
        f = prog_fhandle.get();
    if (!f || idx >= f->numFiles()) throw PyError("UnboundLocalError", "local variable 'instr' referenced before assignment");
    return f->getFilename(idx);
}

void UserInterface::refreshFileHandlers() {
    instr_fhandle = std::make_unique<FileHandler>(instrumentDir("instr"), std::vector<std::string>{".instr"});
    sc_fhandle = std::make_unique<FileHandler>(instrumentDir("supercollider"), std::vector<std::string>{".scd"});
    puredata_fhandle = std::make_unique<FileHandler>(instrumentDir("puredata"), std::vector<std::string>{".pd"});
    prog_fhandle = std::make_unique<FileHandler>(instrumentDir("programs"), std::vector<std::string>{".prog"});
    if (script_fhandle) {
        script_fhandle->stopPolling();
        scripts_shown = false;
    }
    script_fhandle = std::make_unique<ScriptHandler>();
}

void UserInterface::setCurrentInstr(const std::string &instr) {
    refreshFileHandlers();
    currentInstr = instr;
    controlhandler->setCurrentInstr(instr);
    struct Bank {
        FileHandler *handle;
        const char *name;
    };
    const Bank banks[] = {{instr_fhandle.get(), "instr"},
                          {sc_fhandle.get(), "supercollider"},
                          {puredata_fhandle.get(), "puredata"},
                          {prog_fhandle.get(), "programs"}};
    for (auto &b : banks) {
        long long tempidx = b.handle->getIndex(instr);
        if (tempidx < 0) continue;
        // Only update if the instr is found.
        controlhandler->setInstrSelIdx(tempidx);
        controlhandler->setInstrSelOffset(tempidx < 5 ? 0 : tempidx - 4);
        controlhandler->setInstrSelBank(b.name);
        controlhandler->setInstrSelNumFiles(b.handle->numFiles());
        break;
    }
}

nebio::Color UserInterface::blendColor(const nebio::Color &a, const nebio::Color &b, double amount) const {
    double newred = (a.red() * (1.0 - amount)) + (b.red() * amount);
    double newgreen = (a.green() * (1.0 - amount)) + (b.green() * amount);
    double newblue = (a.blue() * (1.0 - amount)) + (b.blue() * amount);
    return {newred, newgreen, newblue};
}

}  // namespace neb
