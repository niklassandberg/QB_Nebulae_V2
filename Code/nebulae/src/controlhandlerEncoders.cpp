#include "controlhandlerEncoders.h"
#include "nebassert.h"

#include <algorithm>

#include "digitaldata.h"
#include "nebio.h"

namespace neb {

const std::vector<std::string> kEncoders = {"speed", "pitch"};
const std::vector<std::string> kCvAssignButtons = {"file", "reset"};

namespace {

// kHoldPins, in this order: Python iterates a set here, an order that
// changes with the hash seed (only matters when two buttons go down in one pass).
const std::vector<std::pair<std::string, int>> kHoldPins = {
    {"record", kPinRecord}, {"file", kPinNext}, {"reset", kPinReset}, {"freeze", kPinFreeze}, {"source", kPinSource}};

bool Contains(const std::vector<std::string> &aList, const std::string &aX) {
    return std::find(aList.begin(), aList.end(), aX) != aList.end();
}


EncoderPages *Lookup(const EncoderMap &aMap, const std::string &aKey) {
    for (auto &kv : aMap)
        if (kv.first == aKey) return kv.second;
    return nullptr;
}

}  // namespace

int HoldPin(const std::string &aButton) {
    // NebConfig checks the hold: buttons when it reads them.
    for (auto &kv : kHoldPins)
        if (kv.first == aButton) return kv.second;
    NEB_ASSERT(false, "no hold button %s", aButton.c_str());
}

EncoderControlHandler::EncoderControlHandler(Csound *aCsound, int aNumberFiles, const ConfigBlock *aConfigData,
                                             std::string aInstr, std::string aBank, int aOscPort, HandlerEnv aEnv)
    : ControlHandler(aCsound, aNumberFiles, aConfigData, std::move(aInstr), std::move(aBank), std::move(aEnv)),
      oscPort(aOscPort) {
    for (auto &name : kEncoders) {
        mRawOwned.push_back(std::make_unique<ControlChannel>(nullptr, name, 0, "rawencoder"));
        encoders[name]["hybrid"] = &Channel(name);
        encoders[name]["rawencoder"] = mRawOwned.back().get();
    }
}

void EncoderControlHandler::SetConfig(const NebConfig &aConfig, const std::string &aPagesPath) {
    SetRawActive(false);
    rawReady = false;
    // The old instrument's LED colours.
    nebio::led_clear_sc();
    nebio::engine_set(EngineTarget(), EnginePrefix());
    reserved = ReservedPaths();
    refused = aConfig.ReservedRoutes(reserved);
    for (auto &name : kEncoders) {
        std::string source = aConfig.EncoderType(name);
        if (!encoders[name].count(source) && source != "pages") {
            NLOG(mLog, ERROR, "%s,%s: not in this bank, hybrid", name.c_str(), source.c_str());
            source = "hybrid";
        }
        ControlChannel *now_ = encoders[name].at(source == "pages" ? "hybrid" : source);
        ControlChannel *old = &Channel(name);
        if (now_ != old) {
            // Same index: resistNormalSettings() pairs channels[i] with altchannels[i].
            *std::find(channels.begin(), channels.end(), old) = now_;
            channelByName[name] = now_;
        }
        NLOG(mLog, INFO, "%s: %s", name.c_str(), source.c_str());
    }
    auto [oscBindings, errors] = aConfig.OscBindings();
    for (auto &error : errors) NLOG(mLog, ERROR, "nebconfig: %s", error.c_str());
    SetBindings(oscBindings);
    SetPages(aConfig, aPagesPath);
    SetButtonConfig(aConfig);
    SetSpeedLeds(aConfig);
}

void EncoderControlHandler::RoutePath(const std::string &aPath, double aValue) {
    if (!reserved.count(aPath)) SendPath(aPath, aValue);
}

void EncoderControlHandler::SendControls(const std::vector<ControlChannel *> &aChans) {
    for (auto *chn : aChans) {
        double value = chn->GetValue();
        auto sent = sentValues.find(chn);
        if (sent != sentValues.end() && sent->second == value) continue;
        if (chn->kind == ControlChannel::Kind::RawEncoder || !SendsControl(chn->name)) continue;
        sentValues[chn] = value;
        SendBound(chn->name, value);
    }
    SendPages();
}

void EncoderControlHandler::SendAll() {
    std::vector<ControlChannel *> all(channels);
    all.insert(all.end(), altchannels.begin(), altchannels.end());
    for (auto *chn : all)
        if (chn->kind != ControlChannel::Kind::RawEncoder) chn->Update();
    SendControls(all);
}

void EncoderControlHandler::UpdateAll() {
    CountUpdateAll();
    mShiftReg.Update();
    UpdateSourceState();
    mFileResetCvAssign = !pages.empty();
    UpdateButtonCombo();
    UpdateSecondary();
    ApplyInputLevel();

    if (controlMode == "secondary controls") {
        SendAll();
    } else if (controlMode == "instr selector") {
        UpdateInstrSelector();
    } else {
        UpdateCvAssign();
        UpdateHoldLayer();
        for (auto *chn : channels) {
            if (chn->kind == ControlChannel::Kind::RawEncoder) continue;  // the engine reads it itself
            if (chn->name != "sourcegate") chn->SetIgnoreHid(false);
            chn->Update();
        }
        SendControls(channels);
    }
}

void EncoderControlHandler::EnterInstrSelMode() {
    SetRawActive(false);
    if (!refused.empty()) nebio::led_animation_stop();  // the refused instrument's red pulse hides the selector
    ControlHandler::EnterInstrSelMode();
}

void EncoderControlHandler::SetButtonConfig(const NebConfig &aNebConfig) {
    double output_period = aNebConfig.OutputPeriod();
    for (auto &ctrl : kDigitalControls) {
        ControlChannel *chn = nullptr;
        if (channelByName.count(ctrl))
            chn = channelByName.at(ctrl);
        else if (altChannelByName.count(ctrl))
            chn = altChannelByName.at(ctrl);
        const std::vector<std::string> *config = aNebConfig.Entry(ctrl);
        if ((!config || config->empty()) && defaultConfig.count(ctrl)) config = &defaultConfig.at(ctrl);
        if (!chn || !config || config->size() < 2) continue;
        const std::string &mode = (*config)[0];
        const std::string &edge = (*config)[1];
        chn->SetMode(mode, edge);
        chn->SetOutputPeriod(mode == "triggered" ? output_period : kDefaultOutputPeriod);
    }
}

void EncoderControlHandler::SetBindings(const std::vector<OscBinding> &aOscBindings) {
    bindings.clear();
    for (auto &b : aOscBindings) bindings[b.control].push_back(Target{b.path, b.lo, b.hi, b.curve});
    std::vector<ControlChannel *> all(channels);
    all.insert(all.end(), altchannels.begin(), altchannels.end());
    defaultNames.clear();
    for (auto *chn : all) {
        if (bindings.count(chn->name)) continue;
        defaultNames.push_back(chn->name);
        bindings[chn->name] = {Target{"/" + chn->name, 0.0, 1.0, "raw"}};
    }
    ForgetSent();
}

void EncoderControlHandler::SetSpeedLeds(const NebConfig &aConfig) {
    speedLeds = aConfig.SpeedLeds();
}

std::optional<double> EncoderControlHandler::PlaybackSpeed() {
    double speed = Channel("speed").GetValue();
    if (speedLeds == "off") return std::nullopt;
    for (auto &kv : pages)
        if (kv.first == "speed") return std::nullopt;
    if (speedLeds == "playback") {
        const Target &t = bindings.at("speed").front();
        return Scale(speed, t.lo, t.hi, t.curve);
    }
    return speed * 8.0 - 4.0;
}

void EncoderControlHandler::SendBound(const std::string &aName, double aValue, bool aFull) {
    auto it = bindings.find(aName);
    if (it == bindings.end()) return;
    for (auto &t : it->second) {
        double out = Scale(aValue, t.lo, t.hi, t.curve);
        auto sent = oscSent.find(t.path);
        if (sent != oscSent.end() && !aFull && sent->second == out) continue;
        RoutePath(t.path, out);
        if (sent == oscSent.end())
            oscSent.emplace(t.path, out);
        else
            sent->second = out;
    }
}

EncoderPages *EncoderControlHandler::MakePages(const std::string &aEncoder, const PageList &aSpecs,
                                               std::optional<std::string> aCvTarget, std::optional<Colour> aHold) {
    std::vector<Page *> list;
    for (auto &p : aSpecs) {
        std::vector<PageTarget> more;
        for (auto &r : p.more) more.push_back(PageTarget{r.path, r.lo, r.hi, r.curve});
        mOwnedPages.push_back(
            std::make_unique<Page>(p.name, p.path, p.lo, p.hi, p.curve, p.value, p.step, more));
        list.push_back(mOwnedPages.back().get());
    }
    mOwnedEncoderPages.push_back(std::make_unique<EncoderPages>(aEncoder, list, std::move(aCvTarget), aHold));
    return mOwnedEncoderPages.back().get();
}

void EncoderControlHandler::SetPages(const NebConfig &aConfig, const std::string &aPagesPath) {
    SavePages();  // the previous instrument's
    auto [entries, errors] = aConfig.PageSpecs();
    for (auto &error : errors) NLOG(mLog, ERROR, "nebconfig: %s", error.c_str());
    auto targets = aConfig.CvTargets();
    std::vector<std::unique_ptr<Page>> oldPages;
    std::vector<std::unique_ptr<EncoderPages>> oldEncoderPages;
    oldPages.swap(mOwnedPages);
    oldEncoderPages.swap(mOwnedEncoderPages);
    pages.clear();
    for (auto &[name, specs] : entries) {
        if (aConfig.EncoderType(name) != "pages") continue;
        std::optional<std::string> target;
        for (auto &t : targets)
            if (t.first == name) target = t.second;
        pages.emplace_back(name, MakePages(name, specs, target, std::nullopt));
    }
    auto [layers, holdErrors] = aConfig.HoldPages();
    for (auto &error : holdErrors) NLOG(mLog, ERROR, "nebconfig: %s", error.c_str());
    holds.clear();
    for (auto &[layer, encoderSpecs] : layers) {
        Colour colour = layer.find('+') != std::string::npos ? kHold2Colour : kHoldColour;
        EncoderMap map;
        for (auto &[name, specs] : encoderSpecs) map.emplace_back(name, MakePages(name, specs, std::nullopt, colour));
        holds.emplace_back(layer, map);
    }
    allPages = pages;
    for (auto &[layer, map] : holds)
        for (auto &[name, p] : map) allPages.emplace_back(layer + ":" + name, p);
    holdActive.reset();
    CombosChanged();
    pageState = std::make_unique<PageState>(aPagesPath);
    pageState->Load(AllPages());
    pageSent.clear();
    cvAssign = false;
    sentValues.clear();
}

void EncoderControlHandler::SaveInstrument() {
    ControlHandler::SaveInstrument();
    SavePages();
    // Nebulae saves what it sends; this is for the engine's own values.
    SendPath(EnginePrefix() + "/save", 1);
}

void EncoderControlHandler::CloseSockets() {
    SetRawActive(false);
    SaveInstrument();
    ControlHandler::CloseSockets();
    CloseEngine();
}

void EncoderControlHandler::SendPath(const std::string &aPath, double aValue) { nebio::osc_send(aPath, aValue); }

void EncoderControlHandler::OpenEngine() { nebio::osc_open(oscPort); }

void EncoderControlHandler::CloseEngine() { nebio::osc_close(); }

void EncoderControlHandler::EnterNormalMode() {
    OpenEngine();
    EnterEngineMode(EngineMode());
}

std::vector<ControlChannel *> EncoderControlHandler::RawChannels() const {
    std::vector<ControlChannel *> out;
    for (auto *chn : channels)
        if (chn->kind == ControlChannel::Kind::RawEncoder) out.push_back(chn);
    return out;
}

bool EncoderControlHandler::IsRaw(std::string_view aName) {
    auto it = channelByName.find(aName);
    return it != channelByName.end() && it->second->kind == ControlChannel::Kind::RawEncoder;
}

// The engine has the encoders (raw) and its button LED bar or point
// (/neb/led/progress, /neb/led/point) only in normal mode: the instr
// selector and the secondary controls need them.
void EncoderControlHandler::SetRawActive(bool aState) {
    for (auto *chn : RawChannels()) chn->Raw()->SetActive(aState);
    for (auto &name : kEncoders) nebio::encoder_set_click(name, aState);
    nebio::led_progress_shown(aState);
}

void EncoderControlHandler::StartRawEncoders() {
    rawReady = true;
    pageSent.clear();
    ForgetSent();
    nebio::engine_start_listener();
    if (controlMode == EngineMode()) SetRawActive(true);
}

void EncoderControlHandler::EnterEngineMode(const std::string &aMode) {
    ControlHandler::EnterEngineMode(aMode);
    AltChannel("source_alt").SetValue(0);
    if (rawReady) SetRawActive(true);
}

void EncoderControlHandler::EnterSecondaryMode() {
    SetRawActive(false);
    ControlHandler::EnterSecondaryMode();
}

void EncoderControlHandler::SavePages() {
    if (pageState && pageState->dirtyTime) pageState->Save(AllPages());
}

const EncoderMap *EncoderControlHandler::HoldLayer(const std::string &aLayer) const {
    for (auto &kv : holds)
        if (kv.first == aLayer) return &kv.second;
    return nullptr;
}

EncoderPages *EncoderControlHandler::GetEncoderPages(const std::string &aEncoder) const {
    if (holdActive) {
        if (const EncoderMap *layer = HoldLayer(*holdActive))
            if (EncoderPages *p = Lookup(*layer, aEncoder)) return p;
    }
    return Lookup(pages, aEncoder);
}

void EncoderControlHandler::PageStep(const std::string &aEncoder, double aSteps) {
    TouchedPages(aEncoder).Step(aSteps);
    pageState->Changed(now);
}

void EncoderControlHandler::PageJump(const std::string &aEncoder, double aSteps) {
    TouchedPages(aEncoder).Move(kPageJump * aSteps);
    pageState->Changed(now);
}

void EncoderControlHandler::NextPage(const std::string &aEncoder) { TouchedPages(aEncoder).NextPage(); }

EncoderPages &EncoderControlHandler::TouchedPages(const std::string &aEncoder) {
    EncoderPages *p = GetEncoderPages(aEncoder);
    NEB_ASSERT(p, "encoder %s has no pages", aEncoder.c_str());
    if (p->hold) mComboStack.MarkUsed();
    return *p;
}

void EncoderControlHandler::SetCvOn(const std::string &aEncoder, bool aOn) {
    EncoderPages *p = Lookup(pages, aEncoder);
    NEB_ASSERT(p, "encoder %s has no pages", aEncoder.c_str());
    p->SetCandidate(aOn);
}

void EncoderControlHandler::UpdateCvAssign() {
    // The file+reset layer: left for a longer combination (file+reset+record)
    // or released, the targets chosen so far are kept.
    bool want = !pages.empty() && ComboLayer() == kLayerFileReset;
    if (want && !cvAssign) {
        cvAssign = true;
        sentValues.clear();
        holdActive.reset();
        for (auto &kv : pages) kv.second->StartChoosing();
        for (auto &name : kCvAssignButtons) SendControl(name, 0);
    } else if (cvAssign && !want) {
        cvAssign = false;
        sentValues.clear();
        bool changed = false;
        for (auto &kv : pages) changed = kv.second->CommitCandidate() || changed;
        if (changed) {
            pageState->Changed(now);
            std::string targets;
            for (auto &[e, p] : pages)
                targets += (targets.empty() ? "" : ", ") + e + " -> " + p->cvTarget.value_or("none");
            NLOG(mLog, INFO, "CV targets: %s", targets.c_str());
        }
    }
}

// The encoders show and change the active combination's hold: layer, while
// CV targets are not being chosen.
void EncoderControlHandler::UpdateHoldLayer() {
    int layer = cvAssign ? -1 : ComboLayer() - kLayerInstrument;
    std::optional<std::string> active;
    if (layer >= 0 && layer < static_cast<int>(holds.size())) active = holds[static_cast<size_t>(layer)].first;
    if (active == holdActive) return;
    if (holdActive) LogHold(*holdActive);
    holdActive = active;
}

void EncoderControlHandler::AddInstrumentCombos(combos::Table &aTable) {
    for (size_t i = 0; i < holds.size(); ++i) {
        const std::string &layer = holds[i].first;
        combos::Buttons pins;
        size_t start = 0;
        while (start <= layer.size()) {
            size_t end = std::min(layer.find('+', start), layer.size());
            pins.push_back(HoldPin(layer.substr(start, end - start)));
            start = end + 1;
        }
        if (!aTable.Add(pins, kLayerInstrument + static_cast<int>(i)))
            NLOG(mLog, ERROR, "hold:%s: the same buttons as Nebulae's own, not used", layer.c_str());
    }
}

void EncoderControlHandler::LogHold(const std::string &aLayer) {
    std::string shown;
    if (const EncoderMap *map = HoldLayer(aLayer))
        for (auto &[e, p] : *map) shown += (shown.empty() ? "" : ", ") + e + " " + p->CurrentPage().name;
    NLOG(mLog, INFO, "hold %s: %s", aLayer.c_str(), shown.c_str());
}

bool EncoderControlHandler::SendsControl(const std::string &aName) const {
    if (Lookup(pages, aName)) return false;
    return !(cvAssign && Contains(kCvAssignButtons, aName));
}

double EncoderControlHandler::EncoderCv(const std::string &aEncoder) {
    ControlChannel &chn = Channel(aEncoder);
    auto staticVal = chn.GetStaticVal();
    NEB_ASSERT(staticVal, "encoder %s has no static value", aEncoder.c_str());
    return chn.GetValue() - *staticVal;
}

void EncoderControlHandler::SendPages(bool aFull) {
    for (auto &[key, p] : AllPages()) {
        double cv = p->hold ? 0.0 : EncoderCv(key);
        p->EachOutput(cv, [&](const std::string &aPath, double aOut) {
            auto it = pageSent.find(aPath);
            if (it != pageSent.end() && !aFull && it->second == aOut) return;
            RoutePath(aPath, aOut);
            if (it == pageSent.end())
                pageSent.emplace(aPath, aOut);
            else
                it->second = aOut;
        });
    }
    if (pageState) pageState->SaveIfDue(now, AllPages());
}

}  // namespace neb
