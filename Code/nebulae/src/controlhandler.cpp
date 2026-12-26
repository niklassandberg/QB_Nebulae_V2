#include "controlhandler.h"
#include "nebassert.h"

#include <cmath>

#include "configsettings.h"
#include "digitaldata.h"
#include "fastmath.h"
#include "nebio.h"
#include "nebmixer.h"

namespace neb {

const std::vector<std::string> kDigitalControls = {
    "reset", "freeze", "source", "record", "file", "filestate", "sourcegate",
    "reset_alt", "freeze_alt", "source_alt", "record_alt", "file_alt"};

namespace {

// A value for a log line: None when there is none.
std::string Opt(std::optional<double> aV) { return aV ? NumText(*aV) : "None"; }

// lround: to the nearest whole number, halves away from zero.
long long NowMs() { return std::llround(TheClock().time() * 1000); }

ControlChannel &Find(const std::map<std::string, ControlChannel *, std::less<>> &aChannels, std::string_view aName) {
    auto it = aChannels.find(aName);
    NEB_ASSERT(it != aChannels.end(), "no channel %.*s", static_cast<int>(aName.size()), aName.data());
    return *it->second;
}

}  // namespace

ControlHandler::ControlHandler(Csound *aCsound, int aNumberFiles, const ConfigBlock *aConfigData,
                               std::string aInstr, std::string aBank, HandlerEnv aEnv)
    : currentInstr(std::move(aInstr)), currentBank(std::move(aBank)), mCsound(aCsound), mNumFiles(aNumberFiles),
      mConfigData(aConfigData), mEnv(std::move(aEnv)), mSettings(aConfigData) {
    nebio::Inputs();
    auto rates = nebio::set_input_rates(TheConfigSettings().NebioScanHz(), TheConfigSettings().NebioDigitalHz(),
                                        TheConfigSettings().NebioAdcHz());
    NLOG(mLog, INFO, "nebio input rates (scan, digital, adc): (%d, %d, %d)", std::get<0>(rates),
         std::get<1>(rates), std::get<2>(rates));
    if (TheConfigSettings().NebioFastGpio())
        NLOG(mLog, INFO, "nebio fast GPIO requested: %s",
             nebio::set_fast_gpio(true) ? "on" : "refused, using libgpiod");
    else
        NLOG(mLog, INFO, "nebio fast GPIO: off (libgpiod)");
    if (nebio::set_gate_interrupts(TheConfigSettings().GateInterrupts(), TheConfigSettings().GateHoldoffMs()))
        NLOG(mLog, INFO, "nebio gates: interrupts");
    else
        NLOG(mLog, INFO, "nebio gates: polled, hold-off %.1f ms", TheConfigSettings().GateHoldoffMs());

    mSettings.filepath = mEnv.settingsDir;
    mSettings.Read();
    now = NowMs();
    updateAllLogTime = now;
    prepModeChangeTime = now;

    PopulateDefaultConfig();
    std::optional<double> output_period;
    if (mConfigData && mConfigData->count("output_period"))
        output_period = ParseDouble(mConfigData->at("output_period").at(0));

    std::map<std::string, std::vector<std::string>> digitalConfig;
    for (auto &ctrl : kDigitalControls) {
        if (mConfigData && mConfigData->count(ctrl))
            digitalConfig[ctrl] = mConfigData->at(ctrl);
        else
            digitalConfig[ctrl] = defaultConfig.at(ctrl);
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

    channels = {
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
    altchannels = {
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
    instrSelControls = {
        digital("record_instr", 0, kButtonSrGateNone, -1, kPinRecord, triggered),
        digital("file_instr", 0, kButtonSrGateNone, -1, kPinNext, triggered),
        digital("source_instr", 0, kButtonSrGateNone, -1, kPinSource, triggered),
        digital("reset_instr", 0, kButtonSrGateNone, -1, kPinReset, triggered),
        digital("freeze_instr", 0, kButtonSrGateNone, -1, kPinFreeze, triggered),
    };
    if (output_period) {
        std::vector<ControlChannel *> all(channels);
        all.insert(all.end(), altchannels.begin(), altchannels.end());
        for (auto *chn : all) {
            auto it = digitalConfig.find(chn->name);
            if (it != digitalConfig.end() && it->second.at(0) == "triggered") chn->SetOutputPeriod(*output_period);
        }
    }

    for (auto *chn : channels) channelByName[chn->name] = chn;
    for (auto *chn : altchannels) altChannelByName[chn->name] = chn;
    for (auto *chn : instrSelControls) instrChannelByName[chn->name] = chn;
    for (auto *chn : channels)
        if (chn->kind == ControlChannel::Kind::Digital && chn->name != "file" && chn->name != "filestate")
            editFunctionFlag[chn->name] = false;

    // Instruments read the source button itself as gksourcebuttonstate.
    if (mCsound) mSourceState = mCsound->ChannelPtr("source_state", kCsoundControlChannel | kCsoundInputChannel);
    mEolComm = std::make_unique<CommChannel>(mCsound, "eol");
    mSizeStatusComm = std::make_unique<CommChannel>(mCsound, "sizestatus");
    mRecordStatusComm = std::make_unique<CommChannel>(mCsound, "recordstatus");
    mBufferSizeComm = std::make_unique<CommChannel>(mCsound, "bufferlength");
    Channel("filestate").SetIgnoreGate(true);
    Channel("sourcegate").SetIgnoreHid(true);
    inTicks = ClampTo(mSettings.Load("input_level").value_or(kInputLevel0Db), 0.0, kInputLevelMax);
}

ControlHandler::~ControlHandler() {
    if (mWriteThread.joinable()) mWriteThread.join();
}

ControlChannel *ControlHandler::Own(std::unique_ptr<ControlChannel> aChn) {
    mOwned.push_back(std::move(aChn));
    return mOwned.back().get();
}

ControlChannel &ControlHandler::Channel(std::string_view aName) { return Find(channelByName, aName); }
ControlChannel &ControlHandler::AltChannel(std::string_view aName) { return Find(altChannelByName, aName); }
ControlChannel &ControlHandler::InstrChannel(std::string_view aName) { return Find(instrChannelByName, aName); }

int ControlHandler::InputClipCount() { return nebio::card_clip_count(); }

void ControlHandler::EnterNormalMode() {
    NLOG(mLog, INFO, "entering normal");
    for (auto *chn : channels) chn->MuteCSound(false);
    if (controlMode == "secondary controls") ResistSecondarySettings();
    SaveInstrument();
    AltChannel("source_alt").SetValue(0);
    prevControlMode = controlMode;
    controlMode = "normal";
}

void ControlHandler::EnterEngineMode(const std::string &aMode) {
    prevControlMode = controlMode;
    if (controlMode == "secondary controls") ResistSecondarySettings();
    for (auto *chn : channels) chn->MuteCSound(true);
    controlMode = aMode;
    SaveInstrument();
}

void ControlHandler::SaveInstrument() {
    mSettings.Update(now);
    mSettings.Write();
}

void ControlHandler::EnterSecondaryMode() {
    if (controlMode == "normal" || controlMode == "puredata" || controlMode == "supercollider" ||
        controlMode == "programs") {
        NLOG(mLog, INFO, "entering secondary");
        ResistNormalSettings();
        prevControlMode = controlMode;
        controlMode = "secondary controls";
    }
    for (auto *chn : channels) chn->SetIgnoreHid(true);
    SaveInstrument();
}

void ControlHandler::EnterInstrSelMode() {
    if (controlMode == "secondary controls") ResistSecondarySettings();
    if (controlMode == "normal" || controlMode == "puredata" || controlMode == "supercollider" ||
        controlMode == "programs" || controlMode == "secondary controls") {
        NLOG(mLog, INFO, "entering instr selector");
        controlMode = "instr selector";
    }
    SaveInstrument();
    for (auto *chn : channels) chn->MuteCSound(true);
}

void ControlHandler::ResistNormalSettings() {
    for (size_t i = 0; i < 8; ++i) altchannels.at(i)->SetModeChangeValue(channels.at(i)->GetPotValue().value_or(0));
}

void ControlHandler::ResistSecondarySettings() {
    for (size_t i = 0; i < 8; ++i) channels.at(i)->SetModeChangeValue(channels.at(i)->GetPotValue().value_or(0));
}

void ControlHandler::PopulateDefaultConfig() {
    bool normal = controlMode == "normal" || controlMode == "secondary controls";
    bool engine = controlMode == "puredata" || controlMode == "supercollider" || controlMode == "programs";
    if (!normal && !engine) return;
    defaultConfig["reset"] = {"triggered", "rising"};
    defaultConfig["freeze"] = {"latching", "rising"};
    defaultConfig["source"] = {"latching", "falling"};
    defaultConfig["file"] = {normal ? "incremental" : "latching", "falling"};
    defaultConfig["record"] = {"latching", "rising"};
    defaultConfig["filestate"] = {"momentary", "rising"};
    defaultConfig["reset_alt"] = {"triggered", "rising"};
    defaultConfig["freeze_alt"] = {"latching", "rising"};
    defaultConfig["source_alt"] = {"latching", "falling"};
    defaultConfig["file_alt"] = {"incremental", "falling"};
    defaultConfig["record_alt"] = {"latching", "falling"};
    defaultConfig["sourcegate"] = {"triggered", "rising"};
    defaultConfig["ksmps"] = {"128"};
    defaultConfig["sr"] = {"44100"};
}

void ControlHandler::RestoreAltToDefault() {
    for (auto *chn : altchannels) {
        double nowval = chn->GetPotValue().value_or(0);
        if (auto def = mSettings.GetDefault(chn->name)) chn->SetValue(*def);
        chn->SetModeChangeValue(nowval);
        auto hybrid = chn->kind == ControlChannel::Kind::Hybrid ? chn->GetStaticVal() : std::nullopt;
        mSettings.Save(chn->name, hybrid ? *hybrid : chn->GetValue());
    }
    // Written now: the combination's reset comes with no mode change, which
    // would write it otherwise.
    SaveInstrument();
}

void ControlHandler::SetInputLevel(double aTicks) {
    aTicks = ClampTo(aTicks, 0.0, kInputLevelMax);
    if (aTicks == inTicks) return;
    inTicks = aTicks;
    mSettings.Save("input_level", aTicks);
}

void ControlHandler::ApplyInputLevel() {
    if (appliedInTicks == inTicks) return;
    appliedInTicks = inTicks;
    nebmixer::InputLevel(inTicks);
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
    if (controlMode == "instr selector") {
        mComboStack.Reset();
        return;
    }
    // The buttons only: the shift register also has the source gate, which
    // reads high with no cable in it.
    static constexpr int kButtonPins[] = {kPinRecord, kPinNext, kPinSource, kPinReset, kPinFreeze};
    std::array<bool, combos::kPins> down{};
    for (int pin : kButtonPins) down[static_cast<size_t>(pin)] = mShiftReg.RawState(pin);
    mComboStack.Update(down, now);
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
        nebio::set_eol(!(mEolComm->GetState() > 0));
    else
        nebio::set_eol(true);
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
    auto it = editFunctionFlag.find(aName);
    return it != editFunctionFlag.end() && it->second;
}

void ControlHandler::ClearEditFunctionFlag(std::string_view aName) {
    auto it = editFunctionFlag.find(aName);
    if (it != editFunctionFlag.end()) it->second = false;
}

void ControlHandler::SetEditFunctionFlag(std::string_view aName) {
    auto it = editFunctionFlag.find(aName);
    if (it != editFunctionFlag.end()) it->second = true;
}

void ControlHandler::CountUpdateAll() {
    now = NowMs();
    ++updateAllCount;
    if (now - updateAllLogTime >= 10000) {
        if (Logger::RootLevel() <= STATS) {
            NLOG(mLog, STATS, "updateAll: %.1f calls/s (total %lld)",
                 (updateAllCount - updateAllLogCount) * 1000.0 / static_cast<double>(now - updateAllLogTime),
                 updateAllCount);
            NLOG(mLog, STATS, "nebio: %s", nebio::stats().c_str());
        }
        updateAllLogCount = updateAllCount;
        updateAllLogTime = now;
    }
}

void ControlHandler::UpdateSecondary() {
    if (!mComboStack.HasLayer(kLayerSecondary)) {
        prepModeChange = false;
        if (controlMode == "secondary controls") EnterNormalMode();
        return;
    }
    if (controlMode == "secondary controls") return;
    if (!prepModeChange) {
        prepModeChange = true;
        prepModeChangeTime = now;
    }
    if (now - prepModeChangeTime > 175) {
        prepModeChange = false;
        EnterSecondaryMode();
        // Held this long it was no press of source's own.
        mComboStack.MarkUsed();
    }
}

void ControlHandler::UpdateInstrSelector() {
    for (size_t idx = 0; idx < instrSelControls.size(); ++idx) {
        ControlChannel *chn = instrSelControls[idx];
        chn->Update();
        if (chn->GetValue() == 1) {
            long long sel_idx = static_cast<long long>(idx) + instrSelOffset;
            if (sel_idx < instrSelNumfiles) instrSelIdx = sel_idx;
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

    if (controlMode == "secondary controls") {
        for (auto *chn : channels) chn->Update();
        for (auto *chn : altchannels) {
            chn->Update();
            mSettings.Save(chn->name, chn->GetValue());
        }
        if (currentInstr == "a_granularlooper")
            Channel("file").Digital()->SetIncOrder(static_cast<int>(GetAltValue("file_alt")));
    } else if (controlMode == "instr selector") {
        UpdateInstrSelector();
    } else {
        bool file_edit = Channel("filestate").GetValue() == 1;
        double source_state = GetValue("source");
        bool granular = currentInstr == "a_granularlooper";
        Channel("source").SetIgnoreGate(GetAltValue("freeze_alt") == 1 && granular);

        for (auto *chn : channels) {
            const std::string &name = chn->name;
            if (name != "sourcegate") chn->SetIgnoreHid(false);
            chn->Update();
            if (granular && name == "file") {
                if (source_state == 1)
                    chn->SetValue(staticFileIdx);
                else
                    staticFileIdx = chn->GetValue();
            }
            if (name == "filestate") continue;
            mSettings.Save(name, chn->kind == ControlChannel::Kind::Hybrid ? *chn->GetStaticVal() : chn->GetValue());
            if (file_edit && chn->kind == ControlChannel::Kind::Digital && name != "file") {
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
        try {
            WriteBufferToAudioFile();
        } catch (const std::exception &e) {
            NLOG(mLog, ERROR, "Writing the buffer failed: %s", e.what());
        }
        mWriteRunning = false;
    });
}

void ControlHandler::PrintAllControls() {
    std::string line = "############################\nPrimary Channels:";
    for (size_t i = 0; i < channels.size(); ++i) {
        if (i % 4 == 0) line += "\n";
        line += channels[i]->name + ": " + NumText(channels[i]->GetValue()) + "\t";
    }
    line += "\nSecondary Channels:";
    for (size_t i = 0; i < altchannels.size(); ++i) {
        if (i % 4 == 0) line += "\n";
        line += altchannels[i]->name + ": " + NumText(altchannels[i]->GetValue()) + "\t";
    }
    line += "\n############################\n\nComm Channels:krecordstatus: " +
            NumText(mRecordStatusComm->GetState()) + "\n\n############################\n";
    NLOG(mLog, INFO, "%s", line.c_str());
}

void ControlHandler::PrintAllControlsVerbose() {
    std::string line = "############################\nPrimary Channel Pots:";
    for (size_t i = 0; i < channels.size(); ++i) {
        if (i % 4 == 0) line += "\n";
        line += channels[i]->name + ": " + Opt(channels[i]->GetPotValue()) + "\t";
    }
    line += "\nPrimary Channel CVs:";
    for (size_t i = 0; i < channels.size(); ++i) {
        if (i % 4 == 0) line += "\n";
        line += channels[i]->name + ": " + Opt(channels[i]->GetCvValue()) + "\t";
    }
    line += "\nSecondary Channels:";
    for (size_t i = 0; i < altchannels.size(); ++i) {
        if (i % 4 == 0) line += "\n";
        line += altchannels[i]->name + ": " + NumText(altchannels[i]->GetValue()) + "\t";
    }
    line += "\n############################\n";
    NLOG(mLog, INFO, "%s", line.c_str());
}

void ControlHandler::WriteBufferToAudioFile() {
    bool success = false;
    if (mCsound) {
        NLOG(mLog, INFO, "Started Writing Buffer");
        writingBuffer = true;
        mBufferSizeComm->Update();
        double length = mBufferSizeComm->GetState();
        if (length > 0) {
            NLOG(mLog, INFO, "%s", NumText(length).c_str());
            NLOG(mLog, INFO, "Getting tables from Csound");
            std::vector<double> left = mCsound->table(200), right = mCsound->table(201);
            NLOG(mLog, INFO, "Jumping to WaveWriter");
            if (mEnv.writer) {
                mEnv.writer->pcm16 = TheConfigSettings().Buffer16Bit();
                success = mEnv.writer->WriteStereoWaveFile(left, right, length);
                NLOG(mLog, INFO, "Finished Writing Buffer");
            } else {
                NLOG(mLog, ERROR, "No WaveWriter: the buffer is not written");
            }
        } else {
            NLOG(mLog, INFO, "Buffer is currently empty");
        }
        writingBuffer = false;
    }
    if (!success) bufferFailure = true;
}

}  // namespace neb
