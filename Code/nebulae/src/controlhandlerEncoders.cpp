#include "controlhandlerEncoders.h"

#include <algorithm>

#include "digitaldata.h"
#include "nebio.h"

namespace neb {

const std::vector<std::string> ENCODERS = {"speed", "pitch"};
const std::vector<std::string> CV_ASSIGN_BUTTONS = {"file", "reset"};
const std::vector<std::string> HOLD_EDGE_MODES = {"latching", "triggered", "incremental"};

namespace {

// HOLD_PINS, in this order: Python iterates a set here, an order that
// changes with the hash seed (only matters when two buttons go down in one pass).
const std::vector<std::pair<std::string, int>> HOLD_PINS = {
    {"record", PIN_RECORD}, {"file", PIN_NEXT}, {"reset", PIN_RESET}, {"freeze", PIN_FREEZE}, {"source", PIN_SOURCE}};

bool contains(const std::vector<std::string> &list, const std::string &x) {
    return std::find(list.begin(), list.end(), x) != list.end();
}

std::string firstButton(const std::string &layer) { return layer.substr(0, layer.find('+')); }

EncoderPages *lookup(const EncoderMap &map, const std::string &key) {
    for (auto &kv : map)
        if (kv.first == key) return kv.second;
    return nullptr;
}

}  // namespace

int holdPin(const std::string &button) {
    for (auto &kv : HOLD_PINS)
        if (kv.first == button) return kv.second;
    throw PyError("KeyError", button);
}

EncoderControlHandler::EncoderControlHandler(Csound *csound, int numberFiles, const ConfigBlock *configData,
                                             std::string instr, std::string bank, int oscPort_, HandlerEnv env)
    : ControlHandler(csound, numberFiles, configData, std::move(instr), std::move(bank), std::move(env)),
      oscPort(oscPort_) {
    for (auto &name : ENCODERS) {
        rawOwned_.push_back(std::make_unique<ControlChannel>(nullptr, name, 0, "rawencoder"));
        encoders[name]["hybrid"] = &channel(name);
        encoders[name]["rawencoder"] = rawOwned_.back().get();
    }
}

void EncoderControlHandler::setConfig(const NebConfig &config, const std::string &pages_path) {
    setRawActive(false);
    rawReady = false;
    // The old instrument's LED colours.
    nebio::led_clear_sc();
    nebio::engine_set(engineTarget(), enginePrefix());
    reserved = reservedPaths();
    refused = config.reservedRoutes(reserved);
    for (auto &name : ENCODERS) {
        std::string source = config.encoderType(name);
        if (!encoders[name].count(source) && source != "pages") {
            NLOG(log_, ERROR, "%s,%s: not in this bank, hybrid", name.c_str(), source.c_str());
            source = "hybrid";
        }
        ControlChannel *now_ = encoders[name].at(source == "pages" ? "hybrid" : source);
        ControlChannel *old = &channel(name);
        if (now_ != old) {
            // Same index: resistNormalSettings() pairs channels[i] with altchannels[i].
            *std::find(channels.begin(), channels.end(), old) = now_;
            channeldict[name] = now_;
        }
        NLOG(log_, INFO, "%s: %s", name.c_str(), source.c_str());
    }
    auto [oscBindings, errors] = config.oscBindings();
    for (auto &error : errors) NLOG(log_, ERROR, "nebconfig: %s", error.c_str());
    setBindings(oscBindings);
    setPages(config, pages_path);
    setButtonConfig(config);
    setSpeedLeds(config);
}

void EncoderControlHandler::routePath(const std::string &path, double value) {
    if (!reserved.count(path)) sendPath(path, value);
}

void EncoderControlHandler::sendControls(const std::vector<ControlChannel *> &chans) {
    for (auto *chn : chans) {
        double value = chn->getValue();
        auto sent = sentValues_.find(chn);
        if (sent != sentValues_.end() && sent->second == value) continue;
        if (chn->source == "rawencoder" || !sendsControl(chn->name)) continue;
        sentValues_[chn] = value;
        sendBound(chn->name, value);
    }
    sendPages();
}

void EncoderControlHandler::sendAll() {
    std::vector<ControlChannel *> all(channels);
    all.insert(all.end(), altchannels.begin(), altchannels.end());
    for (auto *chn : all)
        if (chn->source != "rawencoder") chn->update();
    sendControls(all);
}

void EncoderControlHandler::updateAll() {
    countUpdateAll();
    shiftReg_.update();
    handleSourceHold();

    if (control_mode == "secondary controls") {
        sendAll();
        setInputLevel(getAltValue("speed_alt"));
    } else if (control_mode == "instr selector") {
        updateInstrSelector();
    } else {
        updateCvAssign();
        updateHolds();
        for (auto *chn : channels) {
            if (chn->source == "rawencoder") continue;  // the engine reads it itself
            if (chn->name != "sourcegate") chn->setIgnoreHID(buttonBlocked(chn->name));
            chn->update();
        }
        sendControls(channels);
    }
}

void EncoderControlHandler::enterInstrSelMode() {
    setRawActive(false);
    if (!refused.empty()) nebio::led_animation_stop();  // the refused instrument's red pulse hides the selector
    ControlHandler::enterInstrSelMode();
}

void EncoderControlHandler::setButtonConfig(const NebConfig &nebConfig) {
    double output_period = nebConfig.outputPeriod();
    std::set<std::string> first = holdFirstButtons();
    for (auto &ctrl : DIGITAL_CONTROLS) {
        ControlChannel *chn = nullptr;
        if (channeldict.count(ctrl))
            chn = channeldict.at(ctrl);
        else if (altchanneldict.count(ctrl))
            chn = altchanneldict.at(ctrl);
        const std::vector<std::string> *config = nebConfig.entry(ctrl);
        if ((!config || config->empty()) && defaultConfig.count(ctrl)) config = &defaultConfig.at(ctrl);
        if (!chn || !config || config->size() < 2) continue;
        const std::string &mode = (*config)[0];
        std::string edge = (*config)[1];
        if (first.count(ctrl)) {
            if (contains(HOLD_EDGE_MODES, mode))
                edge = "falling";
            else
                NLOG(log_, WARNING, "%s,%s: also on while held for its hold: layer", ctrl.c_str(), mode.c_str());
        }
        chn->setMode(mode, edge);
        chn->setOutputPeriod(mode == "triggered" ? output_period : DEFAULT_OUTPUT_PERIOD);
    }
}

void EncoderControlHandler::setBindings(const std::vector<OscBinding> &oscBindings) {
    bindings.clear();
    for (auto &b : oscBindings) bindings[b.control].push_back(Target{b.path, b.lo, b.hi, b.curve});
    std::vector<ControlChannel *> all(channels);
    all.insert(all.end(), altchannels.begin(), altchannels.end());
    default_names.clear();
    for (auto *chn : all) {
        if (bindings.count(chn->name)) continue;
        default_names.push_back(chn->name);
        bindings[chn->name] = {Target{"/" + chn->name, 0.0, 1.0, "raw"}};
    }
    forgetSent();
}

void EncoderControlHandler::setSpeedLeds(const NebConfig &config) {
    speed_leds = config.speedLeds();
}

std::optional<double> EncoderControlHandler::playbackSpeed() {
    double speed = channel("speed").getValue();
    if (speed_leds == std::optional<std::string>("off")) return std::nullopt;
    for (auto &kv : pages)
        if (kv.first == "speed") return std::nullopt;
    if (speed_leds == std::optional<std::string>("playback")) {
        const Target &t = bindings.at("speed").front();
        return scale(speed, t.lo, t.hi, t.curve);
    }
    return speed * 8.0 - 4.0;
}

void EncoderControlHandler::sendBound(const std::string &name, double value, bool full) {
    auto it = bindings.find(name);
    if (it == bindings.end()) return;
    for (auto &t : it->second) {
        double out = scale(value, t.lo, t.hi, t.curve);
        auto sent = osc_sent.find(t.path);
        if (full || sent == osc_sent.end() || sent->second != out) {
            routePath(t.path, out);
            osc_sent[t.path] = out;
        }
    }
}

EncoderPages *EncoderControlHandler::makePages(const std::string &encoder, const PageList &specs,
                                               std::optional<std::string> cv_target, std::optional<Colour> hold) {
    std::vector<Page *> list;
    for (auto &p : specs) {
        std::vector<PageTarget> more;
        for (auto &r : p.more) more.push_back(PageTarget{r.path, r.lo, r.hi, r.curve});
        ownedPages_.push_back(
            std::make_unique<Page>(p.name, p.path, p.lo, p.hi, p.curve, p.value, p.step, more));
        list.push_back(ownedPages_.back().get());
    }
    ownedEncoderPages_.push_back(std::make_unique<EncoderPages>(encoder, list, std::move(cv_target), hold));
    return ownedEncoderPages_.back().get();
}

void EncoderControlHandler::setPages(const NebConfig &config, const std::string &pages_path) {
    savePages();  // the previous instrument's
    auto [entries, errors] = config.encoderPages();
    for (auto &error : errors) NLOG(log_, ERROR, "nebconfig: %s", error.c_str());
    auto targets = config.cvTargets();
    std::vector<std::unique_ptr<Page>> oldPages;
    std::vector<std::unique_ptr<EncoderPages>> oldEncoderPages;
    oldPages.swap(ownedPages_);
    oldEncoderPages.swap(ownedEncoderPages_);
    pages.clear();
    for (auto &[name, specs] : entries) {
        if (config.encoderType(name) != "pages") continue;
        std::optional<std::string> target;
        for (auto &t : targets)
            if (t.first == name) target = t.second;
        pages.emplace_back(name, makePages(name, specs, target, std::nullopt));
    }
    auto [layers, holdErrors] = config.holdPages();
    for (auto &error : holdErrors) NLOG(log_, ERROR, "nebconfig: %s", error.c_str());
    holds.clear();
    for (auto &[layer, encoderSpecs] : layers) {
        Colour colour = layer.find('+') != std::string::npos ? HOLD2_COLOUR : HOLD_COLOUR;
        EncoderMap map;
        for (auto &[name, specs] : encoderSpecs) map.emplace_back(name, makePages(name, specs, std::nullopt, colour));
        holds.emplace_back(layer, map);
    }
    hold_since.clear();
    hold_active.reset();
    hold_used = false;
    hold_blocked.clear();
    pageState = std::make_unique<PageState>(pages_path);
    pageState->load(allPages());
    page_sent.clear();
    cv_assign = false;
    sentValues_.clear();
}

EncoderMap EncoderControlHandler::allPages() const {
    EncoderMap out = pages;
    for (auto &[layer, map] : holds)
        for (auto &[name, p] : map) out.emplace_back(layer + ":" + name, p);
    return out;
}

std::set<std::string> EncoderControlHandler::holdFirstButtons() const {
    std::set<std::string> out;
    for (auto &kv : holds) out.insert(firstButton(kv.first));
    return out;
}

std::set<std::string> EncoderControlHandler::holdButtons() const {
    std::set<std::string> out;
    for (auto &kv : holds) {
        const std::string &layer = kv.first;
        size_t plus = layer.find('+');
        out.insert(layer.substr(0, plus));
        if (plus != std::string::npos) out.insert(layer.substr(plus + 1));
    }
    return out;
}

void EncoderControlHandler::saveInstrument() {
    ControlHandler::saveInstrument();
    savePages();
    // Nebulae saves what it sends; this is for the engine's own values.
    sendPath(enginePrefix() + "/save", 1);
}

void EncoderControlHandler::closeSockets() {
    setRawActive(false);
    saveInstrument();
    ControlHandler::closeSockets();
    closeEngine();
}

void EncoderControlHandler::sendPath(const std::string &path, double value) { nebio::osc_send(path, value); }

void EncoderControlHandler::openEngine() { nebio::osc_open(oscPort); }

void EncoderControlHandler::closeEngine() { nebio::osc_close(); }

void EncoderControlHandler::enterNormalMode() {
    openEngine();
    enterEngineMode(engineMode());
}

std::vector<ControlChannel *> EncoderControlHandler::rawChannels() const {
    std::vector<ControlChannel *> out;
    for (auto *chn : channels)
        if (chn->source == "rawencoder") out.push_back(chn);
    return out;
}

bool EncoderControlHandler::isRaw(const std::string &name) {
    auto it = channeldict.find(name);
    return it != channeldict.end() && it->second->source == "rawencoder";
}

// The engine has the encoders (raw) and its button LED bar or point
// (/neb/led/progress, /neb/led/point) only in normal mode: the instr
// selector and the secondary controls need them.
void EncoderControlHandler::setRawActive(bool state) {
    for (auto *chn : rawChannels()) chn->raw()->setActive(state);
    for (auto &name : ENCODERS) nebio::encoder_set_click(name, state);
    nebio::led_progress_shown(state);
}

void EncoderControlHandler::startRawEncoders() {
    rawReady = true;
    page_sent.clear();
    forgetSent();
    nebio::engine_start_listener();
    if (control_mode == engineMode()) setRawActive(true);
}

void EncoderControlHandler::enterEngineMode(const std::string &mode) {
    ControlHandler::enterEngineMode(mode);
    altChannel("source_alt").setValue(0);
    if (rawReady) setRawActive(true);
}

void EncoderControlHandler::enterSecondaryMode() {
    setRawActive(false);
    ControlHandler::enterSecondaryMode();
}

void EncoderControlHandler::savePages() {
    if (pageState && pageState->dirty_time) pageState->save(allPages());
}

const EncoderMap *EncoderControlHandler::holdLayer(const std::string &layer) const {
    for (auto &kv : holds)
        if (kv.first == layer) return &kv.second;
    return nullptr;
}

EncoderPages *EncoderControlHandler::encoderPages(const std::string &encoder) const {
    if (hold_active) {
        if (const EncoderMap *layer = holdLayer(*hold_active))
            if (EncoderPages *p = lookup(*layer, encoder)) return p;
    }
    return lookup(pages, encoder);
}

void EncoderControlHandler::pageStep(const std::string &encoder, double steps) {
    touchedPages(encoder).step(steps);
    pageState->changed(now);
}

void EncoderControlHandler::pageJump(const std::string &encoder, double steps) {
    touchedPages(encoder).move(PAGE_JUMP * steps);
    pageState->changed(now);
}

void EncoderControlHandler::nextPage(const std::string &encoder) { touchedPages(encoder).nextPage(); }

EncoderPages &EncoderControlHandler::touchedPages(const std::string &encoder) {
    EncoderPages *p = encoderPages(encoder);
    if (!p) throw PyError("AttributeError", "'NoneType' object has no attribute 'hold'");
    if (p->hold) hold_used = true;
    return *p;
}

void EncoderControlHandler::setCvOn(const std::string &encoder, bool on) {
    EncoderPages *p = lookup(pages, encoder);
    if (!p) throw PyError("KeyError", encoder);
    p->setCandidate(on);
}

void EncoderControlHandler::updateCvAssign() {
    bool held_next = shiftReg_.state(PIN_NEXT);
    bool held_reset = shiftReg_.state(PIN_RESET);
    if (held_next && held_reset && !cv_assign && !pages.empty()) {
        cv_assign = true;
        sentValues_.clear();
        hold_active.reset();
        for (auto &kv : pages) kv.second->startChoosing();
        for (auto &name : CV_ASSIGN_BUTTONS) {
            channel(name).setIgnoreNextButton();
            sendControl(name, 0);
        }
    } else if (cv_assign && !held_next && !held_reset) {
        cv_assign = false;
        sentValues_.clear();
        bool changed = false;
        for (auto &kv : pages) changed = kv.second->commitCandidate() || changed;
        if (changed) {
            pageState->changed(now);
            std::string targets;
            for (auto &[e, p] : pages)
                targets += (targets.empty() ? "" : ", ") + e + " -> " + p->cv_target.value_or("none");
            NLOG(log_, INFO, "CV targets: %s", targets.c_str());
        }
    }
}

// While the button is down the encoders show and change its layer. Its
// release is a press only when short (HOLD_MS) and no encoder was used.
// A second button pressed during the hold (a "record+file" layer) switches
// to that layer until it is released; its own press is dropped, its gate
// still works. Releasing the first button ends both.
// Runs before the channels read the buttons, so those presses are dropped.
// Not while choosing CV targets (file + reset).
void EncoderControlHandler::updateHolds() {
    std::set<std::string> first = holdFirstButtons(), buttons = holdButtons();
    for (auto &[button, pin] : HOLD_PINS) {
        if (!buttons.count(button)) continue;
        if (shiftReg_.state(pin)) {
            if (hold_since.count(button)) continue;
            hold_since[button] = now;
            if (cv_assign) continue;
            if (!hold_active) {
                if (first.count(button)) {
                    hold_active = button;
                    hold_used = false;
                }
            } else if (hold_active->find('+') == std::string::npos) {
                std::string layer = *hold_active + "+" + button;
                if (holdLayer(layer)) {
                    hold_active = layer;
                    hold_used = true;
                    hold_blocked.insert(button);
                }
            }
            continue;
        }
        std::optional<long long> since;
        auto it = hold_since.find(button);
        if (it != hold_since.end()) {
            since = it->second;
            hold_since.erase(it);
        }
        std::string suffix = "+" + button;
        if (hold_blocked.count(button)) {
            hold_blocked.erase(button);
            channel(button).setIgnoreNextButton();
            if (hold_active && hold_active->size() >= suffix.size() &&
                hold_active->compare(hold_active->size() - suffix.size(), suffix.size(), suffix) == 0) {
                logHold(*hold_active);
                hold_active = firstButton(*hold_active);
            }
        } else if (hold_active && firstButton(*hold_active) == button) {
            logHold(*hold_active);
            hold_active.reset();
            bool held = !since || now - *since >= HOLD_MS;
            if (hold_used || held) channel(button).setIgnoreNextButton();
        }
    }
}

void EncoderControlHandler::logHold(const std::string &layer) {
    // Built even when not logged: page() of a layer without pages raises, as in Python.
    std::string shown;
    if (const EncoderMap *map = holdLayer(layer))
        for (auto &[e, p] : *map) shown += (shown.empty() ? "" : ", ") + e + " " + p->page().name;
    NLOG(log_, INFO, "hold %s: %s", layer.c_str(), shown.c_str());
}

bool EncoderControlHandler::sendsControl(const std::string &name) const {
    if (lookup(pages, name)) return false;
    return !(cv_assign && contains(CV_ASSIGN_BUTTONS, name));
}

double EncoderControlHandler::encoderCV(const std::string &encoder) {
    ControlChannel &chn = channel(encoder);
    auto staticVal = chn.getStaticVal();
    if (!staticVal) throw PyError("TypeError", "unsupported operand");
    return chn.getValue() - *staticVal;
}

void EncoderControlHandler::sendPages(bool full) {
    for (auto &[key, p] : allPages()) {
        double cv = p->hold ? 0.0 : encoderCV(key);
        for (auto &[path, out] : p->outputs(cv)) {
            auto it = page_sent.find(path);
            if (full || it == page_sent.end() || it->second != out) {
                routePath(path, out);
                page_sent[path] = out;
            }
        }
    }
    if (pageState) pageState->saveIfDue(now, allPages());
}

}  // namespace neb
