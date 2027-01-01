#include "controls/controlhandlerEncoders.h"
#include "util/nebassert.h"

#include <algorithm>

#include "controls/digitaldata.h"
#include "host/nebio.h"

namespace neb {

const std::vector<std::string> kEncoders = {"speed", "pitch"};
const std::vector<std::string> kCvAssignButtons = {"file", "reset"};

namespace {

// kHoldPins, in this order (it decides which goes first when two buttons go
// down in one pass).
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
      mOscPort(aOscPort) {
    for (auto &name : kEncoders) {
        mRawOwned.push_back(std::make_unique<ControlChannel>(nullptr, name, 0, "rawencoder"));
        mEncoders[name]["hybrid"] = &Channel(name);
        mEncoders[name]["rawencoder"] = mRawOwned.back().get();
    }
}

void EncoderControlHandler::SetConfig(const NebConfig &aConfig, const std::string &aPagesPath) {
    SetRawActive(false);
    mRawReady = false;
    // The old instrument's LED colours.
    nebio::LedClearEngine();
    SetRoutes(aConfig, aPagesPath);
    SetButtonConfig(aConfig);
    SetSpeedLeds(aConfig);
}

void EncoderControlHandler::SetRoutes(const NebConfig &aConfig, const std::string &aPagesPath) {
    mReserved = ReservedPaths();
    mRefused.clear();
    for (auto &address : aConfig.Addresses()) {
        auto path = EnginePath(address);
        if (!path || mReserved.count(*path)) mRefused.push_back(address);
    }
    for (auto &name : kEncoders) {
        std::string source = aConfig.EncoderType(name);
        if (!mEncoders[name].count(source) && source != "pages") {
            NLOG(mLog, ERROR, "%s,%s: not in this bank, hybrid", name.c_str(), source.c_str());
            source = "hybrid";
        }
        ControlChannel *nowChannel = mEncoders[name].at(source == "pages" ? "hybrid" : source);
        ControlChannel *old = &Channel(name);
        if (nowChannel != old) {
            // Same index: resistNormalSettings() pairs channels[i] with altchannels[i].
            *std::find(mChannels.begin(), mChannels.end(), old) = nowChannel;
            mChannelByName[name] = nowChannel;
        }
        NLOG(mLog, INFO, "%s: %s", name.c_str(), source.c_str());
    }
    auto [bindings, errors] = aConfig.SendBindings();
    for (auto &error : errors) NLOG(mLog, ERROR, "nebconfig: %s", error.c_str());
    SetBindings(bindings);
    SetPages(aConfig, aPagesPath);
}

std::optional<std::string> EncoderControlHandler::EnginePath(const std::string &aAddress) const {
    std::string target, name;
    if (!SplitAddress(aAddress, target, name)) return std::nullopt;
    for (auto &spec : mTargets)
        if (spec.name == target) return target + ":" + name;
    return std::nullopt;
}

// "<prefix>/<name>" equal to "<own prefix>/<message>": Pd's pd:pd/save,
// sclang's sclang:save.
std::set<std::string> EncoderControlHandler::ReservedPaths() const {
    std::set<std::string> reserved;
    for (auto &spec : mTargets) {
        if (spec.form != nebio::TargetForm::kPath) continue;
        std::string head = spec.prefix + "/";
        for (auto &message : spec.ownMessages) {
            std::string path = spec.ownPrefix + "/" + message;
            if (path.compare(0, head.size(), head) == 0)
                reserved.insert(spec.name + ":" + path.substr(head.size()));
        }
    }
    return reserved;
}

void EncoderControlHandler::RoutePath(const std::string &aPath, double aValue) {
    if (!aPath.empty() && !mReserved.count(aPath)) SendPath(aPath, aValue);
}

void EncoderControlHandler::SendControls(const std::vector<ControlChannel *> &aChans) {
    for (auto *chn : aChans) {
        double value = chn->GetValue();
        auto sent = mSentValues.find(chn);
        if (sent != mSentValues.end() && sent->second == value) continue;
        if (chn->mKind == ControlChannel::Kind::RawEncoder || !SendsControl(chn->mName)) continue;
        mSentValues[chn] = value;
        SendBound(chn->mName, value);
    }
    SendPages();
}

void EncoderControlHandler::SendAll() {
    std::vector<ControlChannel *> all(mChannels);
    all.insert(all.end(), mAltchannels.begin(), mAltchannels.end());
    for (auto *chn : all)
        if (chn->mKind != ControlChannel::Kind::RawEncoder) chn->Update();
    SendControls(all);
}

void EncoderControlHandler::UpdateAll() {
    CountUpdateAll();
    mShiftReg.Update();
    UpdateSourceState();
    mFileResetCvAssign = !mPages.empty();
    UpdateButtonCombo();
    UpdateSecondary();
    // Under the button combination the encoders are Nebulae's (input level,
    // alt values back), as in the secondary controls.
    bool combo = mRawReady && mControlMode == EngineMode() && ComboHeld();
    if (combo != mComboEncoders) {
        mComboEncoders = combo;
        if (mRawReady && mControlMode == EngineMode()) SetRawActive(!combo);
    }
    ApplyInputLevel();

    if (mControlMode == ControlMode::Secondary) {
        SendAll();
    } else if (mControlMode == ControlMode::InstrSelector) {
        UpdateInstrSelector();
    } else {
        UpdateCvAssign();
        UpdateHoldLayer();
        for (auto *chn : mChannels) {
            if (chn->mKind == ControlChannel::Kind::RawEncoder) continue;  // the engine reads it itself
            if (chn->mName != "sourcegate") chn->SetIgnoreHid(false);
            chn->Update();
        }
        SendControls(mChannels);
    }
}

void EncoderControlHandler::EnterInstrSelMode() {
    SetRawActive(false);
    if (!mRefused.empty()) nebio::LedAnimationStop();  // the refused instrument's red pulse hides the selector
    ControlHandler::EnterInstrSelMode();
}

void EncoderControlHandler::SetButtonConfig(const NebConfig &aNebConfig) {
    // StartEngine refused an instrument whose ksmps/sr are not valid.
    double outputPeriod = aNebConfig.OutputPeriod().value_or(kDefaultOutputPeriod);
    for (auto &ctrl : kDigitalControls) {
        ControlChannel *chn = nullptr;
        if (mChannelByName.count(ctrl))
            chn = mChannelByName.at(ctrl);
        else if (mAltChannelByName.count(ctrl))
            chn = mAltChannelByName.at(ctrl);
        const std::vector<std::string> *config = aNebConfig.Entry(ctrl);
        if ((!config || config->empty()) && mDefaultConfig.count(ctrl)) config = &mDefaultConfig.at(ctrl);
        if (!chn || !config || config->size() < 2) continue;
        const std::string &mode = (*config)[0];
        const std::string &edge = (*config)[1];
        chn->SetMode(mode, edge);
        chn->SetOutputPeriod(mode == "triggered" ? outputPeriod : kDefaultOutputPeriod);
    }
}

void EncoderControlHandler::SetBindings(const std::vector<SendBinding> &aBindings) {
    mBindings.clear();
    for (auto &b : aBindings)
        mBindings[b.control].push_back(Target{EnginePath(b.path).value_or(""), b.lo, b.hi, b.curve});
    if (DefaultSends()) {
        std::vector<ControlChannel *> all(mChannels);
        all.insert(all.end(), mAltchannels.begin(), mAltchannels.end());
        for (auto *chn : all)
            if (!mBindings.count(chn->mName))
                mBindings[chn->mName] = {Target{MainTarget() + ":" + chn->mName, 0.0, 1.0, "raw"}};
    }
    ForgetSent();
}

void EncoderControlHandler::SetSpeedLeds(const NebConfig &aConfig) {
    mSpeedLeds = aConfig.SpeedLeds();
}

std::optional<double> EncoderControlHandler::PlaybackSpeed() {
    double speed = Channel("speed").GetValue();
    if (mSpeedLeds == "off") return std::nullopt;
    for (auto &kv : mPages)
        if (kv.first == "speed") return std::nullopt;
    auto bound = mBindings.find("speed");
    if (mSpeedLeds == "playback" && bound != mBindings.end()) {
        const Target &t = bound->second.front();
        return Scale(speed, t.lo, t.hi, t.curve);
    }
    return speed * 8.0 - 4.0;
}

void EncoderControlHandler::SendBound(const std::string &aName, double aValue, bool aFull) {
    auto it = mBindings.find(aName);
    if (it == mBindings.end()) return;
    for (auto &t : it->second) {
        double out = Scale(aValue, t.lo, t.hi, t.curve);
        auto sent = mOscSent.find(t.path);
        if (sent != mOscSent.end() && !aFull && sent->second == out) continue;
        RoutePath(t.path, out);
        if (sent == mOscSent.end())
            mOscSent.emplace(t.path, out);
        else
            sent->second = out;
    }
}

EncoderPages *EncoderControlHandler::MakePages(const std::string &aEncoder, const PageList &aSpecs,
                                               std::optional<std::string> aCvTarget, std::optional<Colour> aHold) {
    std::vector<Page *> list;
    for (auto &p : aSpecs) {
        std::vector<PageTarget> more;
        for (auto &r : p.more) more.push_back(PageTarget{EnginePath(r.path).value_or(""), r.lo, r.hi, r.curve});
        mOwnedPages.push_back(std::make_unique<Page>(p.name, EnginePath(p.path).value_or(""), p.lo, p.hi, p.curve,
                                                     p.value, p.step, more));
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
    mPages.clear();
    for (auto &[name, specs] : entries) {
        if (aConfig.EncoderType(name) != "pages") continue;
        std::optional<std::string> target;
        for (auto &t : targets)
            if (t.first == name) target = t.second;
        mPages.emplace_back(name, MakePages(name, specs, target, std::nullopt));
    }
    auto [layers, holdErrors] = aConfig.HoldPages();
    for (auto &error : holdErrors) NLOG(mLog, ERROR, "nebconfig: %s", error.c_str());
    mHolds.clear();
    for (auto &[layer, encoderSpecs] : layers) {
        Colour colour = layer.find('+') != std::string::npos ? kHold2Colour : kHoldColour;
        EncoderMap map;
        for (auto &[name, specs] : encoderSpecs) map.emplace_back(name, MakePages(name, specs, std::nullopt, colour));
        mHolds.emplace_back(layer, map);
    }
    mAllPages = mPages;
    for (auto &[layer, map] : mHolds)
        for (auto &[name, p] : map) mAllPages.emplace_back(layer + ":" + name, p);
    mHoldActive.reset();
    CombosChanged();
    mPageState = std::make_unique<PageState>(aPagesPath);
    mPageState->Load(AllPages());
    mPageSent.clear();
    mCvAssign = false;
    mSentValues.clear();
}

void EncoderControlHandler::SaveInstrument() {
    ControlHandler::SaveInstrument();
    SavePages();
    // Nebulae saves what it sends; this is for the engine's own values.
    nebio::TargetSendOwn(MainTarget(), "save", 1);
}

void EncoderControlHandler::CloseSockets() {
    SetRawActive(false);
    SaveInstrument();
    ControlHandler::CloseSockets();
}

const std::string &EncoderControlHandler::MainTarget() const {
    static const std::string kNone;
    return mTargets.empty() ? kNone : mTargets.front().name;
}

void EncoderControlHandler::SendPath(const std::string &aPath, double aValue) {
    size_t colon = aPath.find(':');
    if (colon != std::string::npos)
        nebio::TargetSend(aPath.substr(0, colon), aPath.substr(colon + 1), aValue);
}

void EncoderControlHandler::EnterNormalMode() { EnterEngineMode(EngineMode()); }

std::vector<ControlChannel *> EncoderControlHandler::RawChannels() const {
    std::vector<ControlChannel *> out;
    for (auto *chn : mChannels)
        if (chn->mKind == ControlChannel::Kind::RawEncoder) out.push_back(chn);
    return out;
}

bool EncoderControlHandler::IsRaw(std::string_view aName) {
    auto it = mChannelByName.find(aName);
    return it != mChannelByName.end() && it->second->mKind == ControlChannel::Kind::RawEncoder;
}

// The engine has the encoders (raw) and its button LED bar or point
// (/neb/led/progress, /neb/led/point) only in normal mode: the instr
// selector and the secondary controls need them.
void EncoderControlHandler::SetRawActive(bool aState) {
    using nebio::EncoderUse;
    for (auto &name : kEncoders) {
        EncoderUse use = !aState     ? EncoderUse::kOff
                         : IsRaw(name) ? EncoderUse::kRaw
                                       : EncoderUse::kClick;
        nebio::TargetEncoder(MainTarget(), name, use);
    }
    nebio::LedProgressShown(aState);
}

void EncoderControlHandler::StartRawEncoders() {
    mRawReady = true;
    mPageSent.clear();
    ForgetSent();
    nebio::EngineStartListener();
    if (mControlMode == EngineMode()) SetRawActive(true);
}

void EncoderControlHandler::EnterEngineMode(ControlMode aMode) {
    ControlHandler::EnterEngineMode(aMode);
    AltChannel("source_alt").SetValue(0);
    if (mRawReady) SetRawActive(true);
}

void EncoderControlHandler::EnterSecondaryMode() {
    SetRawActive(false);
    ControlHandler::EnterSecondaryMode();
}

void EncoderControlHandler::SavePages() {
    if (mPageState && mPageState->mDirtyTime) mPageState->Save(AllPages());
}

const EncoderMap *EncoderControlHandler::HoldLayer(const std::string &aLayer) const {
    for (auto &kv : mHolds)
        if (kv.first == aLayer) return &kv.second;
    return nullptr;
}

EncoderPages *EncoderControlHandler::GetEncoderPages(const std::string &aEncoder) const {
    if (mHoldActive) {
        if (const EncoderMap *layer = HoldLayer(*mHoldActive))
            if (EncoderPages *p = Lookup(*layer, aEncoder)) return p;
    }
    return Lookup(mPages, aEncoder);
}

void EncoderControlHandler::PageStep(const std::string &aEncoder, double aSteps) {
    TouchedPages(aEncoder).Step(aSteps);
    mPageState->Changed(mNow);
}

void EncoderControlHandler::PageJump(const std::string &aEncoder, double aSteps) {
    TouchedPages(aEncoder).Move(kPageJump * aSteps);
    mPageState->Changed(mNow);
}

void EncoderControlHandler::NextPage(const std::string &aEncoder) { TouchedPages(aEncoder).NextPage(); }

EncoderPages &EncoderControlHandler::TouchedPages(const std::string &aEncoder) {
    EncoderPages *p = GetEncoderPages(aEncoder);
    NEB_ASSERT(p, "encoder %s has no pages", aEncoder.c_str());
    if (p->mHold) mComboStack.MarkUsed();
    return *p;
}

void EncoderControlHandler::SetCvOn(const std::string &aEncoder, bool aOn) {
    EncoderPages *p = Lookup(mPages, aEncoder);
    NEB_ASSERT(p, "encoder %s has no pages", aEncoder.c_str());
    p->SetCandidate(aOn);
}

void EncoderControlHandler::UpdateCvAssign() {
    // The file+reset layer: left for a longer combination (file+reset+record)
    // or released, the targets chosen so far are kept.
    bool want = !mPages.empty() && ComboLayer() == kLayerFileReset;
    if (want && !mCvAssign) {
        mCvAssign = true;
        mSentValues.clear();
        mHoldActive.reset();
        for (auto &kv : mPages) kv.second->StartChoosing();
        for (auto &name : kCvAssignButtons) SendControl(name, 0);
    } else if (mCvAssign && !want) {
        mCvAssign = false;
        mSentValues.clear();
        bool changed = false;
        for (auto &kv : mPages) changed = kv.second->CommitCandidate() || changed;
        if (changed) {
            mPageState->Changed(mNow);
            std::string targets;
            for (auto &[e, p] : mPages)
                targets += (targets.empty() ? "" : ", ") + e + " -> " + p->mCvTarget.value_or("none");
            NLOG(mLog, INFO, "CV targets: %s", targets.c_str());
        }
    }
}

// The encoders show and change the active combination's hold: layer, while
// CV targets are not being chosen.
void EncoderControlHandler::UpdateHoldLayer() {
    int layer = mCvAssign ? -1 : ComboLayer() - kLayerInstrument;
    std::optional<std::string> active;
    if (layer >= 0 && layer < static_cast<int>(mHolds.size())) active = mHolds[static_cast<size_t>(layer)].first;
    if (active == mHoldActive) return;
    if (mHoldActive) LogHold(*mHoldActive);
    mHoldActive = active;
}

void EncoderControlHandler::AddInstrumentCombos(combos::Table &aTable) {
    for (size_t i = 0; i < mHolds.size(); ++i) {
        const std::string &layer = mHolds[i].first;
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
    if (Lookup(mPages, aName)) return false;
    return !(mCvAssign && Contains(kCvAssignButtons, aName));
}

double EncoderControlHandler::EncoderCv(const std::string &aEncoder) {
    ControlChannel &chn = Channel(aEncoder);
    auto staticVal = chn.GetStaticVal();
    NEB_ASSERT(staticVal, "encoder %s has no static value", aEncoder.c_str());
    return chn.GetValue() - *staticVal;
}

void EncoderControlHandler::SendPages(bool aFull) {
    for (auto &[key, p] : AllPages()) {
        double cv = p->mHold ? 0.0 : EncoderCv(key);
        p->EachOutput(cv, [&](const std::string &aPath, double aOut) {
            auto it = mPageSent.find(aPath);
            if (it != mPageSent.end() && !aFull && it->second == aOut) return;
            RoutePath(aPath, aOut);
            if (it == mPageSent.end())
                mPageSent.emplace(aPath, aOut);
            else
                it->second = aOut;
        });
    }
    if (mPageState) mPageState->SaveIfDue(mNow, AllPages());
}

}  // namespace neb
