#include "controls/controlhandler.h"
#include "util/nebassert.h"

#include <cmath>

#include "config/configsettings.h"
#include "controls/digitaldata.h"
#include "host/nebio.h"
#include "host/nebmixer.h"
#include "util/fastmath.h"

namespace neb {

const std::vector<std::string> kDigitalControls = {
    "reset", "freeze", "source", "record", "file", "filestate", "sourcegate",
    "reset_alt", "freeze_alt", "source_alt", "record_alt", "file_alt"};

namespace {

// A value for a log line: "none" when there is none.
std::string Opt(std::optional<double> aV) { return aV ? NumText(*aV) : "none"; }

// lround: to the nearest whole number, halves away from zero.
long long NowMs() { return std::llround(TheClock().Time() * 1000); }

ControlChannel &Find(const std::map<std::string, ControlChannel *, std::less<>> &aChannels, std::string_view aName) {
    auto it = aChannels.find(aName);
    NEB_ASSERT(it != aChannels.end(), "no channel %.*s", static_cast<int>(aName.size()), aName.data());
    return *it->second;
}

}  // namespace

ControlHandler::ControlHandler(Csound *aCsound, int aNumberFiles, const ConfigBlock *aConfigData,
                               std::string aInstr, std::string aBank, HandlerEnv aEnv)
    : mCurrentInstr(std::move(aInstr)), mCurrentBank(std::move(aBank)), mCsound(aCsound), mNumFiles(aNumberFiles),
      mConfigData(aConfigData), mEnv(std::move(aEnv)), mSettings(aConfigData) {
    nebio::Inputs();
    auto rates = nebio::SetInputRates(TheConfigSettings().NebioScanHz(), TheConfigSettings().NebioDigitalHz(),
                                        TheConfigSettings().NebioAdcHz());
    NLOG(mLog, INFO, "nebio input rates (scan, digital, adc): (%d, %d, %d)", std::get<0>(rates),
         std::get<1>(rates), std::get<2>(rates));
    if (TheConfigSettings().NebioFastGpio())
        NLOG(mLog, INFO, "nebio fast GPIO requested: %s",
             nebio::SetFastGpio(true) ? "on" : "refused, using libgpiod");
    else
        NLOG(mLog, INFO, "nebio fast GPIO: off (libgpiod)");
    if (nebio::SetGateInterrupts(TheConfigSettings().GateInterrupts(), TheConfigSettings().GateHoldoffMs()))
        NLOG(mLog, INFO, "nebio gates: interrupts");
    else
        NLOG(mLog, INFO, "nebio gates: polled, hold-off %.1f ms", TheConfigSettings().GateHoldoffMs());

    mSettings.mFilepath = mEnv.settingsDir;
    mSettings.Read();
    mNow = NowMs();
    mUpdateAllLogTime = mNow;
    mPrepModeChangeTime = mNow;

    PopulateDefaultConfig();
    std::optional<double> outputPeriod;
    if (mConfigData && mConfigData->count("output_period"))
        outputPeriod = ParseDouble(mConfigData->at("output_period").at(0));

    std::map<std::string, std::vector<std::string>> digitalConfig;
    for (auto &ctrl : kDigitalControls) {
        if (mConfigData && mConfigData->count(ctrl))
            digitalConfig[ctrl] = mConfigData->at(ctrl);
        else
            digitalConfig[ctrl] = mDefaultConfig.at(ctrl);
    }

    auto make = [&](const std::string &aName, std::optional<double> aInit, const std::string &aSource,
                    ControlOptions aOpt) {
        if (!aInit) NLOG(mLog, WARNING, "%s: no setting, 0", aName.c_str());
        return Own(std::make_unique<ControlChannel>(mCsound, aName, aInit.value_or(0.0), aSource, std::move(aOpt)));
    };
    auto analog = [&](const std::string &aName, const std::string &aSource, int aDataChannel, int aCvchn = -2,
                      double aMaximum = 1) {
        ControlOptions opt;
        opt.dataChannel = aDataChannel;
        opt.cvchn = aCvchn;
        opt.maximum = aMaximum;
        return make(aName, mSettings.Load(aName), aSource, std::move(opt));
    };
    auto digital = [&](const std::string &aName, std::optional<double> aInit, int aDataChannel, int aGatePin, int aButtonPin,
                       std::optional<std::vector<std::string>> aConfig, double aMaximum = 1) {
        ControlOptions opt;
        opt.dataChannel = aDataChannel;
        opt.sr = &mShiftReg;
        opt.gatePin = aGatePin;
        opt.buttonPin = aButtonPin;
        opt.config = std::move(aConfig);
        opt.maximum = aMaximum;
        return make(aName, aInit, "digital", std::move(opt));
    };
    auto load = [&](const std::string &aName) { return mSettings.Load(aName); };

    mChannels = {
        analog("speed", "hybrid", 1),
        analog("pitch", "hybrid", 4),
        analog("start", "analog", 0),
        analog("size", "analog", 6),
        analog("blend", "analog", 1, 3),
        analog("density", "analog", 2),
        analog("overlap", "analog", 7),
        analog("window", "analog", 5),
        digital("reset", 0, kButtonSrGateGpio, kResetGatePin, kPinReset, digitalConfig["reset"]),
        digital("freeze", load("freeze"), kButtonSrGateGpio, kFreezeGatePin, kPinFreeze, digitalConfig["freeze"]),
        digital("record", load("record"), kButtonSrGateGpio, kRecordGatePin, kPinRecord, digitalConfig["record"]),
        digital("file", load("file"), kButtonSrGateGpio, kNextGatePin, kPinNext, digitalConfig["file"], mNumFiles),
        digital("source", load("source"), kButtonGateSr, kPinSourceGate, kPinSource, digitalConfig["source"]),
        digital("filestate", 0, kButtonSrGateGpio, kNextGatePin, kPinNext, digitalConfig["filestate"]),
        digital("sourcegate", 0, kButtonGateSr, kPinSourceGate, kPinSource, digitalConfig["sourcegate"]),
    };
    mAltchannels = {
        analog("speed_alt", "hybrid", -1),
        analog("pitch_alt", "hybrid", -1),
        analog("start_alt", "analog", 0, -1),
        analog("size_alt", "analog", 6, -1),
        analog("blend_alt", "analog", 1, -1),
        analog("density_alt", "analog", 2, -1),
        analog("overlap_alt", "analog", 7, -1),
        analog("window_alt", "analog", 5, -1),
        digital("reset_alt", load("reset_alt"), kButtonSrGateGpio, kResetGatePin, kPinReset, digitalConfig["reset_alt"]),
        digital("freeze_alt", load("freeze_alt"), kButtonSrGateGpio, kFreezeGatePin, kPinFreeze, digitalConfig["freeze_alt"]),
        digital("source_alt", load("source_alt"), kButtonGateSr, kPinSourceGate, kPinSource, digitalConfig["source_alt"]),
        digital("record_alt", load("record_alt"), kButtonSrGateGpio, kRecordGatePin, kPinRecord, digitalConfig["record_alt"]),
        digital("file_alt", load("file_alt"), kButtonSrGateGpio, kNextGatePin, kPinNext, digitalConfig["file_alt"], 3),
    };
    std::vector<std::string> triggered = {"triggered", "falling"};
    mInstrSelControls = {
        digital("record_instr", 0, kButtonSrGateNone, -1, kPinRecord, triggered),
        digital("file_instr", 0, kButtonSrGateNone, -1, kPinNext, triggered),
        digital("source_instr", 0, kButtonSrGateNone, -1, kPinSource, triggered),
        digital("reset_instr", 0, kButtonSrGateNone, -1, kPinReset, triggered),
        digital("freeze_instr", 0, kButtonSrGateNone, -1, kPinFreeze, triggered),
    };
    if (outputPeriod) {
        std::vector<ControlChannel *> all(mChannels);
        all.insert(all.end(), mAltchannels.begin(), mAltchannels.end());
        for (auto *chn : all) {
            auto it = digitalConfig.find(chn->mName);
            if (it != digitalConfig.end() && it->second.at(0) == "triggered") chn->SetOutputPeriod(*outputPeriod);
        }
    }

    for (auto *chn : mChannels) mChannelByName[chn->mName] = chn;
    for (auto *chn : mAltchannels) mAltChannelByName[chn->mName] = chn;
    for (auto *chn : mInstrSelControls) mInstrChannelByName[chn->mName] = chn;
    for (auto *chn : mChannels)
        if (chn->mKind == ControlChannel::Kind::Digital && chn->mName != "file" && chn->mName != "filestate")
            mEditFunctionFlag[chn->mName] = false;

    // Instruments read the source button itself as gksourcebuttonstate.
    if (mCsound) mSourceState = mCsound->ChannelPtr("source_state", kCsoundControlChannel | kCsoundInputChannel);
    mEolComm = std::make_unique<CommChannel>(mCsound, "eol");
    mSizeStatusComm = std::make_unique<CommChannel>(mCsound, "sizestatus");
    mRecordStatusComm = std::make_unique<CommChannel>(mCsound, "recordstatus");
    mBufferSizeComm = std::make_unique<CommChannel>(mCsound, "bufferlength");
    Channel("filestate").SetIgnoreGate(true);
    Channel("sourcegate").SetIgnoreHid(true);
    mInTicks = ClampTo(mSettings.Load("input_level").value_or(kInputLevel0Db), 0.0, kInputLevelMax);
}

void ControlHandler::AttachCsound(Csound *aCsound) {
    mCsound = aCsound;
    for (auto &chn : mOwned) chn->Attach(mCsound);
    mSourceState = mCsound ? mCsound->ChannelPtr("source_state", kCsoundControlChannel | kCsoundInputChannel)
                           : nullptr;
    for (auto *comm : {mEolComm.get(), mSizeStatusComm.get(), mRecordStatusComm.get(), mBufferSizeComm.get()})
        comm->Attach(mCsound);
}

ControlHandler::~ControlHandler() {
    if (mWriteThread.joinable()) mWriteThread.join();
}

ControlChannel *ControlHandler::Own(std::unique_ptr<ControlChannel> aChn) {
    mOwned.push_back(std::move(aChn));
    return mOwned.back().get();
}

ControlChannel &ControlHandler::Channel(std::string_view aName) { return Find(mChannelByName, aName); }
ControlChannel &ControlHandler::AltChannel(std::string_view aName) { return Find(mAltChannelByName, aName); }
ControlChannel &ControlHandler::InstrChannel(std::string_view aName) { return Find(mInstrChannelByName, aName); }

int ControlHandler::InputClipCount() { return nebio::CardClipCount(); }

const char *ModeName(ControlMode aMode) {
    switch (aMode) {
        case ControlMode::Normal: return "normal";
        case ControlMode::Secondary: return "secondary controls";
        case ControlMode::InstrSelector: return "instr selector";
        case ControlMode::SuperCollider: return "supercollider";
        case ControlMode::PureData: return "puredata";
        case ControlMode::Programs: return "programs";
    }
    return "?";
}

void ControlHandler::EnterNormalMode() {
    NLOG(mLog, INFO, "entering normal");
    for (auto *chn : mChannels) chn->MuteCSound(false);
    if (mControlMode == ControlMode::Secondary) ResistSecondarySettings();
    SaveInstrument();
    AltChannel("source_alt").SetValue(0);
    mPrevControlMode = mControlMode;
    mControlMode = ControlMode::Normal;
}

void ControlHandler::EnterEngineMode(ControlMode aMode) {
    mPrevControlMode = mControlMode;
    if (mControlMode == ControlMode::Secondary) ResistSecondarySettings();
    for (auto *chn : mChannels) chn->MuteCSound(true);
    mControlMode = aMode;
    SaveInstrument();
}

void ControlHandler::SaveInstrument() {
    mSettings.Update(mNow);
    mSettings.Write();
}

void ControlHandler::EnterSecondaryMode() {
    if (mControlMode == ControlMode::Normal || IsEngineMode(mControlMode)) {
        NLOG(mLog, INFO, "entering secondary");
        ResistNormalSettings();
        mPrevControlMode = mControlMode;
        mControlMode = ControlMode::Secondary;
    }
    for (auto *chn : mChannels) chn->SetIgnoreHid(true);
    SaveInstrument();
}

void ControlHandler::EnterInstrSelMode() {
    if (mControlMode == ControlMode::Secondary) ResistSecondarySettings();
    if (mControlMode != ControlMode::InstrSelector) {
        NLOG(mLog, INFO, "entering instr selector");
        mControlMode = ControlMode::InstrSelector;
    }
    SaveInstrument();
    for (auto *chn : mChannels) chn->MuteCSound(true);
}

void ControlHandler::ResistNormalSettings() {
    for (size_t i = 0; i < 8; ++i) mAltchannels.at(i)->SetModeChangeValue(mChannels.at(i)->GetPotValue().value_or(0));
}

void ControlHandler::ResistSecondarySettings() {
    for (size_t i = 0; i < 8; ++i) mChannels.at(i)->SetModeChangeValue(mChannels.at(i)->GetPotValue().value_or(0));
}

void ControlHandler::PopulateDefaultConfig() {
    bool normal = mControlMode == ControlMode::Normal || mControlMode == ControlMode::Secondary;
    bool engine = IsEngineMode(mControlMode);
    if (!normal && !engine) return;
    mDefaultConfig["reset"] = {"triggered", "rising"};
    mDefaultConfig["freeze"] = {"latching", "rising"};
    mDefaultConfig["source"] = {"latching", "falling"};
    mDefaultConfig["file"] = {normal ? "incremental" : "latching", "falling"};
    mDefaultConfig["record"] = {"latching", "rising"};
    mDefaultConfig["filestate"] = {"momentary", "rising"};
    mDefaultConfig["reset_alt"] = {"triggered", "rising"};
    mDefaultConfig["freeze_alt"] = {"latching", "rising"};
    mDefaultConfig["source_alt"] = {"latching", "falling"};
    mDefaultConfig["file_alt"] = {"incremental", "falling"};
    mDefaultConfig["record_alt"] = {"latching", "falling"};
    mDefaultConfig["sourcegate"] = {"triggered", "rising"};
    mDefaultConfig["ksmps"] = {"128"};
    mDefaultConfig["sr"] = {"44100"};
}

void ControlHandler::RestoreAltToDefault() {
    for (auto *chn : mAltchannels) {
        double nowval = chn->GetPotValue().value_or(0);
        if (auto def = mSettings.GetDefault(chn->mName)) chn->SetValue(*def);
        chn->SetModeChangeValue(nowval);
        auto hybrid = chn->mKind == ControlChannel::Kind::Hybrid ? chn->GetStaticVal() : std::nullopt;
        mSettings.Save(chn->mName, hybrid ? *hybrid : chn->GetValue());
    }
    // Written now: the combination's reset comes with no mode change, which
    // would write it otherwise.
    SaveInstrument();
}

void ControlHandler::SetInputLevel(double aTicks) {
    aTicks = ClampTo(aTicks, 0.0, kInputLevelMax);
    if (aTicks == mInTicks) return;
    mInTicks = aTicks;
    mSettings.Save("input_level", aTicks);
}

void ControlHandler::ApplyInputLevel() {
    if (mAppliedInTicks == mInTicks) return;
    mAppliedInTicks = mInTicks;
    nebmixer::InputLevel(mInTicks);
}

void ControlHandler::BuildCombos(const std::string &aNebulaeCombo, const std::string &aSelectorCombo) {
    static const std::map<std::string, int, std::less<>> kPins = {{"record", kPinRecord}, {"file", kPinNext},
                                                                {"source", kPinSource}, {"reset", kPinReset},
                                                                {"freeze", kPinFreeze}};
    auto pinsOf = [](const std::string &aCombo) {
        combos::Buttons pins;
        size_t start = 0;
        while (start < aCombo.size()) {
            size_t end = std::min(aCombo.find(',', start), aCombo.size());
            auto pin = kPins.find(std::string_view(aCombo).substr(start, end - start));
            if (pin != kPins.end()) pins.push_back(pin->second);
            start = end + 1;
        }
        return pins;
    };
    mComboTable.Clear();
    mComboStack.Reset();
    mComboTable.Add({kPinSource}, kLayerSecondary);
    if (!mComboTable.Add(pinsOf(aNebulaeCombo), kLayerNebulae))
        NLOG(mLog, WARNING, "button combination %s: source alone is the secondary controls, not used",
             aNebulaeCombo.c_str());
    if (!aSelectorCombo.empty() && !mComboTable.Add(pinsOf(aSelectorCombo), kLayerSelector))
        NLOG(mLog, WARNING, "instr selector combination %s: already another combination, not used",
             aSelectorCombo.c_str());
    // A file edit acts as the original firmware's: the second button's press
    // given back with file held (UpdateButtonCombo).
    for (auto [pin, layer] : {std::pair{kPinReset, kLayerFileReset}, std::pair{kPinSource, kLayerFileSource},
                              std::pair{kPinFreeze, kLayerFileFreeze}})
        if (!mComboTable.Add({kPinNext, pin}, layer, true))
            NLOG(mLog, WARNING, "file edit %d: already another combination, not used", pin);
    AddInstrumentCombos(mComboTable);
}

void ControlHandler::UpdateButtonCombo() {
    auto &cs = TheConfigSettings();
    if (cs.Generation() != mComboGeneration) {
        mComboGeneration = cs.Generation();
        BuildCombos(cs.ButtonCombo(), cs.SelectorCombo());
    }
    // The instr selector's buttons choose: no combinations there.
    if (mControlMode == ControlMode::InstrSelector) {
        mComboStack.Reset();
        return;
    }
    // The buttons only: the shift register also has the source gate, which
    // reads high with no cable in it.
    static constexpr int kButtonPins[] = {kPinRecord, kPinNext, kPinSource, kPinReset, kPinFreeze};
    std::array<bool, combos::kPins> down{};
    for (int pin : kButtonPins) down[static_cast<size_t>(pin)] = mShiftReg.RawState(pin);
    mComboStack.Update(down, mNow);
    for (size_t pin = 0; pin < combos::kPins; ++pin)
        if (mComboStack.Hidden(static_cast<int>(pin))) mShiftReg.Hide(static_cast<int>(pin));
    for (int pin : mComboStack.TakeReplays()) mShiftReg.Replay(pin);
    for (int layer : mComboStack.TakeActions()) {
        if (layer == kLayerFileReset && mFileResetCvAssign) continue;
        if (layer == kLayerFileReset) mShiftReg.Replay(kPinReset);
        if (layer == kLayerFileSource) mShiftReg.Replay(kPinSource);
        if (layer == kLayerFileFreeze) mShiftReg.Replay(kPinFreeze);
    }
    // The instrument sees file held, also while it waits for a combination,
    // but not inside one other than the file edits.
    Channel("filestate").Digital()->SetReadHidden(!mComboStack.InCombination(kPinNext) ||
                                                  IsFileEdit(mComboStack.ActiveLayer()));
    if (mComboStack.ActiveLayer() == kLayerSelector) EnterInstrSelMode();
}

void ControlHandler::UpdateSourceState() {
    if (mSourceState) mSourceState[0] = mShiftReg.RawState(kPinSource) ? 1.0 : 0.0;
}

void ControlHandler::HandleEndOfLoop() {
    mEolComm->Update();
    mSizeStatusComm->Update();
    if (mSizeStatusComm->GetState() == 0)
        nebio::SetEol(!(mEolComm->GetState() > 0));
    else
        nebio::SetEol(true);
}

void ControlHandler::HandleRecordStatus() {
    mRecordStatusComm->Update();
    if (mRecordStatusComm->FallingEdge()) {
        NLOG(mLog, INFO, "Ending recording.");
        if (GetAltValue("record_alt") == 0) {
            SetValue("record", 0);
            if (GetValue("source") == 1) {
                SetValue("pitch", 0.6);
                SetValue("speed", 0.625);
            }
        }
    }
}

bool ControlHandler::GetEditFunctionFlag(std::string_view aName) const {
    auto it = mEditFunctionFlag.find(aName);
    return it != mEditFunctionFlag.end() && it->second;
}

void ControlHandler::ClearEditFunctionFlag(std::string_view aName) {
    auto it = mEditFunctionFlag.find(aName);
    if (it != mEditFunctionFlag.end()) it->second = false;
}

void ControlHandler::SetEditFunctionFlag(std::string_view aName) {
    auto it = mEditFunctionFlag.find(aName);
    if (it != mEditFunctionFlag.end()) it->second = true;
}

void ControlHandler::CountUpdateAll() {
    mNow = NowMs();
    ++mUpdateAllCount;
    if (mNow - mUpdateAllLogTime >= 10000) {
        if (Logger::RootLevel() <= STATS) {
            NLOG(mLog, STATS, "updateAll: %.1f calls/s (total %lld)",
                 (mUpdateAllCount - mUpdateAllLogCount) * 1000.0 / static_cast<double>(mNow - mUpdateAllLogTime),
                 mUpdateAllCount);
            NLOG(mLog, STATS, "nebio: %s", nebio::Stats().c_str());
        }
        mUpdateAllLogCount = mUpdateAllCount;
        mUpdateAllLogTime = mNow;
    }
}

void ControlHandler::UpdateSecondary() {
    if (!mComboStack.HasLayer(kLayerSecondary)) {
        mPrepModeChange = false;
        if (mControlMode == ControlMode::Secondary) EnterNormalMode();
        return;
    }
    if (mControlMode == ControlMode::Secondary) return;
    if (!mPrepModeChange) {
        mPrepModeChange = true;
        mPrepModeChangeTime = mNow;
    }
    if (mNow - mPrepModeChangeTime > 175) {
        mPrepModeChange = false;
        EnterSecondaryMode();
        // Held this long it was no press of source's own.
        mComboStack.MarkUsed();
    }
}

void ControlHandler::UpdateInstrSelector() {
    for (size_t idx = 0; idx < mInstrSelControls.size(); ++idx) {
        ControlChannel *chn = mInstrSelControls[idx];
        chn->Update();
        if (chn->GetValue() == 1) {
            long long selIdx = static_cast<long long>(idx) + mInstrSelOffset;
            if (selIdx < mInstrSelNumfiles) mInstrSelIdx = selIdx;
        }
    }
}

void ControlHandler::UpdateAll() {
    CountUpdateAll();
    mShiftReg.Update();
    UpdateSourceState();
    UpdateButtonCombo();
    UpdateSecondary();
    ApplyInputLevel();
    HandleEndOfLoop();
    HandleRecordStatus();

    if (mControlMode == ControlMode::Secondary) {
        for (auto *chn : mChannels) chn->Update();
        for (auto *chn : mAltchannels) {
            chn->Update();
            mSettings.Save(chn->mName, chn->GetValue());
        }
        if (mCurrentInstr == "a_granularlooper")
            Channel("file").Digital()->SetIncOrder(static_cast<int>(GetAltValue("file_alt")));
    } else if (mControlMode == ControlMode::InstrSelector) {
        UpdateInstrSelector();
    } else {
        bool fileEdit = Channel("filestate").GetValue() == 1;
        double sourceState = GetValue("source");
        bool granular = mCurrentInstr == "a_granularlooper";
        Channel("source").SetIgnoreGate(GetAltValue("freeze_alt") == 1 && granular);

        for (auto *chn : mChannels) {
            const std::string &name = chn->mName;
            if (name != "sourcegate") chn->SetIgnoreHid(false);
            chn->Update();
            if (granular && name == "file") {
                if (sourceState == 1)
                    chn->SetValue(mStaticFileIdx);
                else
                    mStaticFileIdx = chn->GetValue();
            }
            if (name == "filestate") continue;
            mSettings.Save(name, chn->mKind == ControlChannel::Kind::Hybrid ? *chn->GetStaticVal() : chn->GetValue());
            if (fileEdit && chn->mKind == ControlChannel::Kind::Digital && name != "file") {
                if (chn->HasChanged() && chn->GetTrigSource() == "button") {
                    if (name == "reset") {
                        SetEditFunctionFlag(name);
                    } else if (name == "source") {
                        SetEditFunctionFlag(name);
                        Channel(name).SetIgnoreNextButton();
                    } else if (name == "freeze") {
                        SetEditFunctionFlag(name);
                        Channel(name).SetIgnoreNextButton();
                        Channel(name).SetValue(1 - Channel(name).GetValue());
                        StartWriteThread();
                    }
                    NLOG(mLog, INFO, "channel: %s has changed.", name.c_str());
                    Channel("file").SetIgnoreNextButton();
                }
            }
        }
    }
}

void ControlHandler::StartWriteThread() {
    if (mWriteRunning) {
        NLOG(mLog, INFO, "Write thread still running.");
        return;
    }
    NLOG(mLog, INFO, "Write Thread Starting!");
    if (mWriteThread.joinable()) mWriteThread.join();
    mWriteRunning = true;
    if (mEnv.runWorker) {
        mEnv.runWorker([this] { WriteBufferToAudioFile(); });
        mWriteRunning = false;
        return;
    }
    mWriteThread = std::thread([this] {
        WriteBufferToAudioFile();
        mWriteRunning = false;
    });
}

void ControlHandler::PrintAllControls() {
    std::string line = "############################\nPrimary Channels:";
    for (size_t i = 0; i < mChannels.size(); ++i) {
        if (i % 4 == 0) line += "\n";
        line += mChannels[i]->mName + ": " + NumText(mChannels[i]->GetValue()) + "\t";
    }
    line += "\nSecondary Channels:";
    for (size_t i = 0; i < mAltchannels.size(); ++i) {
        if (i % 4 == 0) line += "\n";
        line += mAltchannels[i]->mName + ": " + NumText(mAltchannels[i]->GetValue()) + "\t";
    }
    line += "\n############################\n\nComm Channels:krecordstatus: " +
            NumText(mRecordStatusComm->GetState()) + "\n\n############################\n";
    NLOG(mLog, INFO, "%s", line.c_str());
}

void ControlHandler::PrintAllControlsVerbose() {
    std::string line = "############################\nPrimary Channel Pots:";
    for (size_t i = 0; i < mChannels.size(); ++i) {
        if (i % 4 == 0) line += "\n";
        line += mChannels[i]->mName + ": " + Opt(mChannels[i]->GetPotValue()) + "\t";
    }
    line += "\nPrimary Channel CVs:";
    for (size_t i = 0; i < mChannels.size(); ++i) {
        if (i % 4 == 0) line += "\n";
        line += mChannels[i]->mName + ": " + Opt(mChannels[i]->GetCvValue()) + "\t";
    }
    line += "\nSecondary Channels:";
    for (size_t i = 0; i < mAltchannels.size(); ++i) {
        if (i % 4 == 0) line += "\n";
        line += mAltchannels[i]->mName + ": " + NumText(mAltchannels[i]->GetValue()) + "\t";
    }
    line += "\n############################\n";
    NLOG(mLog, INFO, "%s", line.c_str());
}

void ControlHandler::WriteBufferToAudioFile() {
    bool success = false;
    if (mCsound) {
        NLOG(mLog, INFO, "Started Writing Buffer");
        mWritingBuffer = true;
        mBufferSizeComm->Update();
        double length = mBufferSizeComm->GetState();
        if (length > 0) {
            NLOG(mLog, INFO, "%s", NumText(length).c_str());
            NLOG(mLog, INFO, "Getting tables from Csound");
            std::vector<double> left = mCsound->Table(200), right = mCsound->Table(201);
            NLOG(mLog, INFO, "Jumping to WaveWriter");
            if (mEnv.writer) {
                mEnv.writer->mPcm16 = TheConfigSettings().Buffer16Bit();
                success = mEnv.writer->WriteStereoWaveFile(left, right, length);
                NLOG(mLog, INFO, "Finished Writing Buffer");
            } else {
                NLOG(mLog, ERROR, "No WaveWriter: the buffer is not written");
            }
        } else {
            NLOG(mLog, INFO, "Buffer is currently empty");
        }
        mWritingBuffer = false;
    }
    if (!success) mBufferFailure = true;
}

}  // namespace neb
