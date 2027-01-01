// Runs a scenario (tests/scenarios/*.txt) against Nebulae and prints the
// trace: "L<line> <result>". The ops, the fakes and the trace format are
// those the Python Nebulae's runner recorded tests/expected/ with.
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "config/configsettings.h"
#include "config/nconfig.h"
#include "config/nebconfig.h"
#include "config/settings.h"
#include "controls/calibration.h"
#include "controls/control.h"
#include "controls/controlhandler.h"
#include "controls/controlhandlerPD.h"
#include "controls/controlhandlerProg.h"
#include "controls/controlhandlerCsound.h"
#include "controls/controlhandlerSC.h"
#include "controls/digitaldata.h"
#include "controls/encoderpages.h"
#include "controls/inputs.h"
#include "engines/conductor.h"
#include "engines/pdengine.h"
#include "engines/programengine.h"
#include "engines/scengine.h"
#include "fake_nebio.h"
#include "host/filehandler.h"
#include "host/nebio.h"
#include "host/nebmixer.h"
#include "nebulae.h"
#include "ui/configpage.h"
#include "util/classlogger.h"
#include "util/fastmath.h"
#include "util/fatal.h"
#include "util/nebassert.h"
#include "util/textfile.h"
#include "util/wavewriter.h"
#include "value.h"
#include "web_request.h"

using namespace neb;
using namespace neb::fakes;

namespace {

// The repository's root, from the scenario's path (Code/nebulae/tests/scenarios/).
std::string gRepo;

// Nebulae's "could not" (nullopt) as the scenario step's error ("E").
template <class T>
T Must(std::optional<T> aV) {
    if (!aV) throw ScenarioError("Error", "failed");
    return std::move(*aV);
}


// "i:3 f:0.5 b:True s:text None L:a,b", else a number.
Value Number(const std::string &aText) {
    std::string low;
    for (char c : aText) low += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low.find_first_of(".e") != std::string::npos || low.find("inf") != std::string::npos ||
        low.find("nan") != std::string::npos) {
        auto f = ParseDouble(aText);
        if (!f) throw ScenarioError("ValueError", "could not convert string to float");
        return F(*f);
    }
    auto i = ParseInt(aText);
    if (!i) throw ScenarioError("ValueError", "invalid literal for int()");
    return I(*i);
}

Value Val(const std::string &aText) {
    if (aText == "None") return Value();
    size_t colon = aText.find(':');
    std::string kind = colon == std::string::npos ? aText : aText.substr(0, colon);
    std::string rest = colon == std::string::npos ? "" : aText.substr(colon + 1);
    if (colon != std::string::npos) {
        if (kind == "i") {
            auto i = ParseInt(rest);
            if (!i) throw ScenarioError("ValueError", "int");
            return I(*i);
        }
        if (kind == "f") {
            auto f = ParseDouble(rest);
            if (!f) throw ScenarioError("ValueError", "float");
            return F(*f);
        }
        if (kind == "b") return B(rest == "True");
        if (kind == "s") return S(rest);
        if (kind == "L") {
            std::vector<Value> out;
            size_t start = 0;
            if (!rest.empty())
                while (true) {
                    size_t c = rest.find(',', start);
                    out.push_back(S(rest.substr(start, c == std::string::npos ? std::string::npos : c - start)));
                    if (c == std::string::npos) break;
                    start = c + 1;
                }
            return L(out);
        }
    }
    return Number(aText);
}

int Ival(const std::string &aT) { return static_cast<int>(ToInt(Number(aT))); }

// A scenario's value as the text a file or request would hold: None is none.
std::optional<std::string> Text(const Value &aV) {
    if (aV.IsNone()) return std::nullopt;
    return aV.mType == Value::Str ? aV.mS : PyStr(aV);
}

std::vector<std::string> Tokens(const std::string &aLine) {
    std::vector<std::string> out;
    std::istringstream in(aLine);
    std::string t;
    while (in >> t) {
        size_t p;
        while ((p = t.find("\\_")) != std::string::npos) t.replace(p, 2, " ");
        out.push_back(t);
    }
    return out;
}

// ---- fakes ------------------------------------------------------------------

class FakeRandom : public Random {
public:
    std::deque<int> mQueue;
    int RandInt(int aA, int aB) override {
        int v = aA;
        if (!mQueue.empty()) {
            v = mQueue.front();
            mQueue.pop_front();
        }
        return std::min(aB, std::max(aA, v));
    }
    std::deque<double> mFloats;
    double RandUnit() override {
        if (mFloats.empty()) return 0.0;
        double v = mFloats.front();
        mFloats.pop_front();
        return v;
    }
};

class FakeCsound : public Csound {
public:
    std::map<std::string, double> mChans;
    std::map<int, std::vector<double>> mTables;
    std::vector<std::string> mCalls;
    std::vector<double> Table(int aNumber) override {
        mCalls.push_back("table(" + std::to_string(aNumber) + ")");
        auto it = mTables.find(aNumber);
        return it == mTables.end() ? std::vector<double>() : it->second;
    }
    double *ChannelPtr(const std::string &aName, int aFlags) override {
        mCalls.push_back("channelPtr(" + aName + "," + std::to_string(aFlags) + ")");
        return &mChans[aName];
    }
    void SetControlChannel(const std::string &aName, double aV) override {
        mCalls.push_back("setControlChannel(" + aName + "," + Num(aV) + ")");
        mChans[aName] = aV;
    }
};

class FakeUsb : public UsbStick {
public:
    bool mMounted = true;
    std::vector<std::string> mCalls;
    void Mount() override { mCalls.push_back("mount"); }
    void Umount() override { mCalls.push_back("umount"); }
    bool IsUsbMounted() override { return mMounted; }
};

class Runner;

class FakeAsound : public Asound {
public:
    explicit FakeAsound(Runner &aR) : mRunner(aR) {}
    Runner &mRunner;
    std::set<std::string> mFail, mNohandle;
    void *const mHandle = reinterpret_cast<void *>(1234);

    static std::string P(void *aX) { return aX ? "n:" + std::to_string(reinterpret_cast<intptr_t>(aX)) : "None"; }
    int Log(const std::string &aName, const std::string &aArgs);
    int MixerOpen(void **, int aMode) override { return Log("snd_mixer_open", "&,n:" + std::to_string(aMode)); }
    int MixerAttach(void *aM, const std::string &aD) override { return Log("snd_mixer_attach", P(aM) + ",s:" + aD); }
    int MixerDetach(void *aM, const std::string &aD) override { return Log("snd_mixer_detach", P(aM) + ",s:" + aD); }
    int MixerSelemRegister(void *aM) override { return Log("snd_mixer_selem_register", P(aM) + ",None,None"); }
    int MixerLoad(void *aM) override { return Log("snd_mixer_load", P(aM)); }
    int MixerClose(void *aM) override { return Log("snd_mixer_close", P(aM)); }
    void *MixerFindSelemName(void *aM, const std::string &aName) override {
        int r = Log("snd_mixer_find_selem", P(aM) + ",s:" + aName);
        (void)r;
        return mNohandle.count("capture") ? nullptr : mHandle;
    }
    int SelemIdMalloc(void **) override { return Log("snd_mixer_selem_id_malloc", "&"); }
    void SelemIdSetName(void *aSid, const std::string &aN) override {
        Log("snd_mixer_selem_id_set_name", P(aSid) + ",s:" + aN);
    }
    void SelemIdSetIndex(void *aSid, unsigned aI) override {
        Log("snd_mixer_selem_id_set_index", P(aSid) + ",n:" + std::to_string(aI));
    }
    void *MixerFindSelem(void *aM, void *aSid) override {
        Log("snd_mixer_find_selem", P(aM) + "," + P(aSid));
        return mNohandle.count("hifi") ? nullptr : mHandle;
    }
    int SelemSetCaptureVolume(void *aE, int aCh, long aV) override {
        return Log("snd_mixer_selem_set_capture_volume", P(aE) + ",n:" + std::to_string(aCh) + ",n:" + std::to_string(aV));
    }
    int SelemSetPlaybackSwitchAll(void *aE, int aV) override {
        return Log("snd_mixer_selem_set_playback_switch_all", P(aE) + ",n:" + std::to_string(aV));
    }
};

// A script of the configsettings page that is done at once.
struct DoneProcess : scripts::Process {
    bool Done() override { return true; }
    void Wait() override {}
};

// The machine under Nebulae: every call into the trace ("host ...").
class FakeHost : public NebulaeHost {
public:
    std::function<void(const std::string &)> mEmit;
    std::function<HandlerEnv()> mEnv;
    std::string mDir;
    FakeCsound mCs;
    int mCsoundFails = 0;  // the next starts that fail
    // procAlive: a started process keeps running (else it exits at once).
    bool mPlaying = true, mProcAlive = true, mProcRunning = false, mPortBusy = true;
    std::optional<JackSettings> mJack;
    std::vector<int> mRates{kDefaultSampleRate};

    static std::string JackText(const JackSettings &aJ) {
        return std::to_string(std::get<0>(aJ)) + "-" + std::to_string(std::get<1>(aJ)) + "-" +
               std::to_string(std::get<2>(aJ));
    }
    static std::string Words(const std::vector<std::string> &aW) {
        std::string out;
        for (auto &x : aW) out += (out.empty() ? "" : " ") + x;
        return out;
    }

    // As the Pi's.
    AudioDevice Audio(AudioApi aApi) override {
        if (aApi == AudioApi::Jack) return {"jack", "", "system:capture_", "system:playback_", 0};
        return {"alsa", "hw:0,0", "", "", 0};
    }
    bool StartCsound(const std::vector<std::string> &aOptions, const std::string &aOrc,
                     const std::string &) override {
        bool ok = mCsoundFails == 0;
        if (!ok) --mCsoundFails;
        mEmit("host startCsound(" + Words(aOptions) + ") orc " +
             std::to_string(std::count(aOrc.begin(), aOrc.end(), '\n')) + " lines: " + (ok ? "ok" : "fails"));
        if (ok) mPlaying = true;
        return ok;
    }
    Csound *GetCsound() override { return &mCs; }
    bool CsoundPlaying() override { return mPlaying; }
    void StopCsound() override { mEmit("host stopCsound"); }
    std::vector<std::string> PdCommand(const std::string &aPatch, const std::vector<std::string> &aAudioFlags) override {
        std::vector<std::string> cmd = {"pd"};
        cmd.insert(cmd.end(), aAudioFlags.begin(), aAudioFlags.end());
        cmd.insert(cmd.end(), {"-nogui", aPatch});
        return cmd;
    }
    bool StartProcess(const std::vector<std::string> &aCommand) override {
        mEmit("host startProcess(" + Words(aCommand) + ")");
        mProcRunning = mProcAlive;
        return true;
    }
    bool ProcessRunning() override { return mProcRunning; }
    void StopProcess() override {
        mEmit("host stopProcess");
        mProcRunning = false;
    }
    bool UdpPortBusy(int aPort) override { return mPortBusy && aPort > 0; }
    void StartSclang() override { mEmit("host startSclang"); }
    void QuitScsynth() override { mEmit("host quitScsynth"); }
    void HandlerCreated(ControlHandler &aH) override {
        mEmit("host handlerCreated");
        if (auto *sc = dynamic_cast<SCControlHandler *>(&aH)) sc->mUdpTables = {mDir + "/proc_udp", mDir + "/proc_udp6"};
    }
    std::vector<int> CardRates() override { return mRates; }
    std::optional<JackSettings> RunningJack() override { return mJack; }
    // Only live mode's: the traces before it have none.
    void SetJackOptions(const std::string &aEnv) override {
        if (aEnv.empty()) return;
        std::string shown = aEnv;
        for (char &ch : shown)
            if (ch == '\n') ch = '|';
        mEmit("host setJackOptions(" + shown + ")");
    }
    void StartJack(const JackSettings &aJ) override {
        mEmit("host startJack(" + JackText(aJ) + ")");
        mJack = aJ;
    }
    void LeaveJack() override {
        mEmit("host leaveJack");
        mJack.reset();
    }
    void ReloadKeeping(const std::string &aBank, const std::string &aName) override {
        mEmit("host reloadKeeping(" + aBank + "," + aName + ")");
    }
    void SwitchKernel(const std::string &aName, const NebConfig &) override {
        mEmit("host kernelSwitch(" + aName + ")");
    }
    void SetupConductor(Conductor &aC) override {
        aC.mDir = mDir + "/audio/";
        aC.mLogPath = mDir + "/csd.log";
    }
    std::string BootInstrPath() override { return mDir + "/bootinstr.txt"; }
    std::string FirmwareDir() override { return mDir + "/fw/"; }
    bool WriteSystemFile(const std::string &aPath, const std::string &aText, std::string &aError) override {
        std::string shown = aText;
        for (auto &c : shown)
            if (c == '\n') c = '|';
        mEmit("host writeSystemFile(" + aPath + ") " + shown);
        return NebulaeHost::WriteSystemFile(aPath, aText, aError);
    }
    HandlerEnv MakeHandlerEnv() override { return mEnv(); }
};

// ---- the runner -----------------------------------------------------------

struct Obj {
    std::unique_ptr<Switch> sw;
    std::unique_ptr<ShiftRegister> sr;
    std::unique_ptr<InputData> data;  // adc, hyb, st, raw, dd
    std::unique_ptr<CommChannel> comm;
    std::unique_ptr<ControlChannel> ctl;
    std::unique_ptr<Page> pg;
    std::unique_ptr<EncoderPages> ep;
    std::unique_ptr<PageState> ps;
    std::unique_ptr<SettingManager> set;
    std::unique_ptr<WaveWriter> wav;
    std::unique_ptr<ConfigSettings> cfg;
    std::unique_ptr<NConfig> ini;
    std::unique_ptr<NebConfig> nc;
    std::unique_ptr<FileHandler> fh;
    std::unique_ptr<Conductor> cd;
    std::unique_ptr<ConfigBlock> ncBlock;  // the handler's configData lives as long as it
    std::unique_ptr<WaveWriter> hWriter;
    std::unique_ptr<ControlHandler> h;
};

FakeClock gFakeClock;
FakeRandom gFakeRandom;
FakeNebioC gClib;
FakeUsb gUsb;

// fatal's exit in the tests.
struct FatalStop {};

class Runner {
public:
    explicit Runner(std::string aDir) : mDir(std::move(aDir)) {
        ::chdir(mDir.c_str());
        gCalibrationPath = Path("calibration_data.txt");
        config::gConfigFile = Path("configsettings.txt");
        config::gRequestFile = Path("config_request");
        config::gCmdline = Path("cmdline.txt");
        // The combination the scenarios are written for, whatever the default.
        config::gButtonComboDefault = "source,file,record";
        config::gSelectorComboDefault = "";
        config::gKernelHasNohlt = [this] { return mCmdlineNohlt; };
        ReloadControlDefaults("./nebulae.opt");

        fatal::gInstrDirs = {{"instr", Path("instr") + "/", ".instr"},
                             {"supercollider", Path("sc") + "/", ".scd"},
                             {"puredata", Path("pd") + "/", ".pd"},
                             {"programs", Path("prog") + "/", ".prog"}};
        fatal::gStick = Path("stick") + "/";
        fatal::gMarker = Path("nebulae-fatal");
        fatal::Backend &b = fatal::TheBackend();
        b.log = [this](const std::string &aLine) { Emit("fatal log " + aLine); };
        b.now = [] { return std::string("2026-11-13 12:00:00"); };
        b.stopNebio = [this] { Emit("fatal stopNebio"); };
        b.stickMounted = [this] { return mStickMounted; };
        b.run = [this](const std::vector<std::string> &aCmd) { return FatalRun(aCmd); };
        b.exit = [this](int aCode) {
            Emit("fatal exit " + std::to_string(aCode));
            throw FatalStop();
        };
    }

    std::string Path(const std::string &aName) const { return mDir + "/" + aName; }
    // The work dir differs between the runners: "W" in the trace.
    void Emit(std::string aText) {
        for (size_t p; (p = aText.find(mDir)) != std::string::npos;) aText.replace(p, mDir.size(), "W");
        mOut.push_back("L" + std::to_string(mLine) + " " + aText);
    }
    void Put(const Value &aV) { Emit(Fmt(aV)); }
    void Put(double aV) { Put(F(aV)); }
    void Put(std::optional<double> aV) { Put(aV ? F(*aV) : Value()); }

    std::vector<std::string> Run(const std::vector<std::string> &aLines) {
        for (size_t n = 0; n < aLines.size(); ++n) {
            std::string l = Strip(aLines[n]);
            if (l.empty() || l[0] == '#') continue;
            mLine = static_cast<int>(n + 1);
            auto t = Tokens(l);
            int saved = mLogs ? CaptureLogs() : -1;
            try {
                Op(t[0], std::vector<std::string>(t.begin() + 1, t.end()));
            } catch (const FatalStop &) {
                Emit("STOPPED");
            } catch (const ScenarioError &) {
                // Only that it failed: which error is a Python name.
                Emit("E");
            } catch (const std::out_of_range &) {
                Emit("E");
            }
            if (saved >= 0) EmitLogs(saved);
        }
        // Nebulae's stop (its engine goes) in the trace too.
        int saved = mLogs ? CaptureLogs() : -1;
        mNeb.reset();
        if (saved >= 0) EmitLogs(saved);
        return mOut;
    }

    std::vector<std::string> mOut;

private:
    Obj &O(const std::string &aId) {
        auto it = mObjs.find(aId);
        if (it == mObjs.end()) throw ScenarioError("KeyError", aId);
        return it->second;
    }

    template <class T>
    T &Data(const std::string &aId) {
        auto *p = dynamic_cast<T *>(O(aId).data.get());
        if (!p) throw ScenarioError("AttributeError", aId);
        return *p;
    }

    EncoderMap PagesMap(const std::string &aSpec) {
        EncoderMap m;
        if (aSpec == "-") return m;
        size_t start = 0;
        while (true) {
            size_t c = aSpec.find(',', start);
            std::string part = aSpec.substr(start, c == std::string::npos ? std::string::npos : c - start);
            size_t eq = part.find('=');
            std::string name = part.substr(0, eq);
            EncoderPages *ep = O(part.substr(eq + 1)).ep.get();
            bool found = false;
            for (auto &kv : m)
                if (kv.first == name) {
                    kv.second = ep;
                    found = true;
                }
            if (!found) m.emplace_back(name, ep);
            if (c == std::string::npos) break;
            start = c + 1;
        }
        return m;
    }

    std::unique_ptr<WaveWriter> MakeWriter() {
        auto w = std::make_unique<WaveWriter>(gUsb, Path("buffer_cnt.txt"), Path("memory") + "/");
        w->mStatvfs = [this](const std::string &) -> std::optional<DiskSpace> {
            if (mHaveDisk) return mDisk;
            struct statvfs st {};
            if (::statvfs(Path("memory").c_str(), &st) != 0) return std::nullopt;
            DiskSpace d;
            d.fBsize = st.f_bsize;
            d.fBfree = st.f_bfree;
            return d;
        };
        return w;
    }

    static void WaveData(const std::string &aKind, size_t aN, std::vector<double> &aLeft, std::vector<double> &aRight) {
        aLeft.assign(aN, 0.0);
        aRight.assign(aN, 0.0);
        for (size_t i = 0; i < aN; ++i) {
            double x = static_cast<double>(i);
            if (aKind == "tri") {
                aLeft[i] = std::fmod(x * 37, 1000.0) / 500.0 - 1.0;
                aRight[i] = std::fmod(x * 91, 999.0) / 499.5 - 1.0;
            } else if (aKind == "ramp") {
                aLeft[i] = std::fmod(x, 200.0) / 100.0 - 1.0;
                aRight[i] = 1.0 - std::fmod(x, 77.0) / 38.5;
            }
        }
    }

    static Value Strs(const std::vector<std::string> &aV) {
        std::vector<Value> l;
        for (auto &x : aV) l.push_back(S(x));
        return L(l);
    }

    static Value PageSpecs(const EncoderPageSpecs &aPages) {
        std::vector<Value> l;
        for (auto &[e, specs] : aPages) {
            std::vector<Value> ps;
            for (auto &p : specs) {
                std::vector<Value> more;
                for (auto &r : p.more) more.push_back(L({S(r.path), F(r.lo), F(r.hi), S(r.curve)}));
                ps.push_back(L({S(p.name), S(p.path), F(p.lo), F(p.hi), S(p.curve), F(p.value), F(p.step), L(more)}));
            }
            l.push_back(L({S(e), L(ps)}));
        }
        return L(l);
    }

    // As sorted(h.osc_sent) / sorted(h.bindings).
    static Value OscSent(const EncoderControlHandler &aH) {
        std::vector<Value> sent;
        for (auto &[k, v] : aH.mOscSent) sent.push_back(L({S(k), F(v)}));
        return L(sent);
    }

    static Value OscBindings(const EncoderControlHandler &aH) {
        std::vector<Value> bindings;
        for (auto &[k, ts] : aH.mBindings) {
            std::vector<Value> l;
            for (auto &t : ts) l.push_back(L({S(t.path), F(t.lo), F(t.hi), S(t.curve)}));
            bindings.push_back(L({S(k), L(l)}));
        }
        return L(bindings);
    }

    EncoderControlHandler &Enc(const std::string &aId) {
        auto *h = dynamic_cast<EncoderControlHandler *>(O(aId).h.get());
        if (!h) throw ScenarioError("AttributeError", aId);
        return *h;
    }

    SCControlHandler &Sc(const std::string &aId) {
        auto *h = dynamic_cast<SCControlHandler *>(O(aId).h.get());
        if (!h) throw ScenarioError("AttributeError", aId);
        return *h;
    }

    std::function<void()> LtCb(const std::string &aName) {
        return [this, aName] { Emit("LONGTOUCH " + aName); };
    }

    void WriteFile(const std::string &aName, const std::vector<std::string> &aA, size_t aFrom) {
        std::string text;
        for (size_t k = aFrom; k < aA.size(); ++k) text += (k > aFrom ? " " : "") + aA[k];
        for (auto &c : text)
            if (c == '|') c = '\n';
        std::ofstream f(Path(aName), std::ios::binary | std::ios::trunc);
        f << text;
    }

    void Op(const std::string &aOp, const std::vector<std::string> &aA);
    void NebioOp(const std::string &aName, const std::vector<std::string> &aA);
    void MethodOp(const std::string &aPrefix, const std::string &aMethod, const std::vector<std::string> &aA);
    void HandlerMethod(ControlHandler &aH, const std::string &aMethod, const std::vector<Value> &aArgs);

    // Returns the timed seconds.
    double Passes(long long aFirst, long long aN, ShiftRegister &aSrg, const std::vector<ControlChannel *> &aChans,
                  std::vector<double> &aLast, std::vector<long long> &aChanges, bool aSend) {
        double total = 0.0;
        for (long long i = aFirst; i < aFirst + aN; ++i) {
            gFakeClock.mT += 0.001;
            for (int k = 0; k < 16; ++k) gClib.mAdc[k] = static_cast<int>((i * 37 + k * 101) % 4096);
            gClib.mSr = static_cast<int>((i / 100) % 256);
            for (int p : {4, 6, 23, 24, 25}) gClib.mGpio[p] = static_cast<int>((i / (50 + p)) % 2);
            nebio::Snapshot();
            auto t0 = std::chrono::steady_clock::now();
            aSrg.Update();
            for (size_t j = 0; j < aChans.size(); ++j) {
                aChans[j]->Update();
                double v = aChans[j]->GetValue();
                if (v != aLast[j]) {
                    ++aChanges[j];
                    aLast[j] = v;
                }
            }
            total += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (aSend)
                for (auto *c : aChans) nebio::TargetSend("sclang", c->mName, c->GetValue());
        }
        return total;
    }

    // "logs 1": the log lines of each op into the trace, without the
    // journal priority and [file:line] (which moves with every edit).
    int CaptureLogs() {
        std::fflush(stderr);
        int saved = ::dup(2);
        FILE *f = std::fopen(Path(".log").c_str(), "w");
        ::dup2(fileno(f), 2);
        std::fclose(f);
        return saved;
    }
    void EmitLogs(int aSaved) {
        std::fflush(stderr);
        ::dup2(aSaved, 2);
        ::close(aSaved);
        std::ifstream in(Path(".log"));
        for (std::string line; std::getline(in, line);) {
            if (line.size() > 2 && line[0] == '<' && line[2] == '>') line.erase(0, 3);
            size_t a = line.find(" ["), b = line.find("]: ");
            if (a != std::string::npos && b != std::string::npos && a < b) line.erase(a, b + 1 - a);
            Emit("log " + line);
        }
    }

    std::string FatalRun(const std::vector<std::string> &aCmd) {
        std::string line;
        for (size_t k = 0; k < aCmd.size(); ++k) line += (k ? " " : "") + aCmd[k];
        Emit("fatal run " + line);
        bool stick = aCmd.size() > 2 && aCmd[1].find("stick.sh") != std::string::npos;
        if (stick && aCmd[2] == "mount" && mStickMountable)
            mStickMounted = true;
        else if (stick && aCmd[2] == "umount")
            mStickMounted = false;
        else if (aCmd[0] == "journalctl")
            return "journal line 1\njournal line 2\n";
        return "";
    }

    std::string mDir;
    int mLine = 0;
    bool mStickMounted = false;
    bool mStickMountable = true;
    std::map<std::string, Obj> mObjs;
    std::unique_ptr<FakeCsound> mCs;
    std::vector<std::unique_ptr<ConfigBlock>> mCfgdatas;
    ConfigBlock *mCfgdata = nullptr;
    std::unique_ptr<FakeAsound> mAsound;
    bool mHaveDisk = false;
    DiskSpace mDisk;
    bool mCmdlineNohlt = false;
    bool mLogs = false;
    // Last: Nebulae stops its engine (host calls) before the rest goes.
    std::unique_ptr<WaveWriter> mNebWriter;
    std::unique_ptr<FakeHost> mHost;
    std::unique_ptr<Nebulae> mNeb;

    friend class FakeAsound;
};

int FakeAsound::Log(const std::string &aName, const std::string &aArgs) {
    mRunner.Emit("asound " + aName + "(" + aArgs + ")");
    return mFail.count(aName) ? -1 : 0;
}

void Runner::Op(const std::string &aOp, const std::vector<std::string> &aA) {
    auto need = [&](size_t aN) {
        if (aA.size() < aN) throw ScenarioError("IndexError", "list index out of range");
    };
    // --- fakes -------------------------------------------------------------------
    if (aOp == "time") { gFakeClock.mT = Val(aA.at(0)).Number(); }
    else if (aOp == "advance") { gFakeClock.mT += Val(aA.at(0)).Number(); }
    else if (aOp == "rand") { for (auto &x : aA) gFakeRandom.mQueue.push_back(Ival(x)); }
    else if (aOp == "ret") { gClib.mRet[aA.at(0)] = Val(aA.at(1)); }
    else if (aOp == "gpio") { gClib.mGpio[Ival(aA.at(0))] = Ival(aA.at(1)); }
    else if (aOp == "sr") { gClib.mSr = Ival(aA.at(0)); }
    else if (aOp == "adc") { gClib.mAdc[Ival(aA.at(0)) * 8 + Ival(aA.at(1))] = Ival(aA.at(2)); }
    else if (aOp == "calls") {
        for (auto &c : gClib.mCalls) Emit("call " + c);
        gClib.mCalls.clear();
    }
    else if (aOp == "cs.new") { mCs = std::make_unique<FakeCsound>(); }
    else if (aOp == "cs.none") { mCs.reset(); }
    else if (aOp == "cs.chan") { mCs->mChans[aA.at(0)] = ToFloat(Val(aA.at(1))); }
    else if (aOp == "cs.read") {
        auto it = mCs->mChans.find(aA.at(0));
        Put(it == mCs->mChans.end() ? Value() : F(it->second));
    }
    else if (aOp == "cs.tables") {
        WaveData(aA.at(0), static_cast<size_t>(Ival(aA.at(1))), mCs->mTables[200], mCs->mTables[201]);
    }
    else if (aOp == "cs.calls") {
        for (auto &c : mCs->mCalls) Emit("cs " + c);
        mCs->mCalls.clear();
    }
    else if (aOp == "usb.mounted") { gUsb.mMounted = aA.at(0) == "1"; }
    else if (aOp == "usb.calls") {
        for (auto &c : gUsb.mCalls) Emit("usb " + c);
        gUsb.mCalls.clear();
    }
    else if (aOp == "disk") {
        mHaveDisk = aA.at(0) != "real";
        if (mHaveDisk) mDisk = {static_cast<unsigned long long>(Ival(aA.at(0))), static_cast<unsigned long long>(Ival(aA.at(1)))};
    }
    else if (aOp == "file.write") { WriteFile(aA.at(0), aA, 1); }
    else if (aOp == "file.read") {
        std::ifstream f(Path(aA.at(0)), std::ios::binary);
        if (!f) { Emit("file " + aA[0] + " missing"); return; }
        std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        std::string shown;  // as Python: the bytes read as Latin-1, printed as UTF-8
        for (unsigned char c : data) {
            if (c == '\n') {
                shown += '|';
            } else if (c < 0x80) {
                shown += static_cast<char>(c);
            } else {
                shown += static_cast<char>(0xC0 | (c >> 6));
                shown += static_cast<char>(0x80 | (c & 0x3F));
            }
        }
        Emit("file " + aA[0] + " " + shown);
    }
    else if (aOp == "file.hex") {
        std::ifstream f(Path(aA.at(0)), std::ios::binary);
        std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        char hex[3];
        std::string h;
        for (size_t k = 0; k < data.size() && k < 48; ++k) {
            std::snprintf(hex, sizeof hex, "%02x", static_cast<unsigned char>(data[k]));
            h += hex;
        }
        // sha256 via the system tool: the test only needs equal hashes.
        std::string cmd = "sha256sum '" + Path(aA[0]) + "'";
        std::FILE *p = popen(cmd.c_str(), "r");
        char buf[128] = {};
        if (p) {
            if (!std::fgets(buf, sizeof buf, p)) buf[0] = 0;
            pclose(p);
        }
        std::string sum(buf);
        sum = sum.substr(0, sum.find(' '));
        Emit("file " + aA[0] + " " + std::to_string(data.size()) + " " + h + " " + sum);
    }
    else if (aOp == "file.rm") { std::remove(Path(aA.at(0)).c_str()); }
    else if (aOp == "bench" || aOp == "soak") {
        bool soak = aOp == "soak";
        size_t at = soak ? 4 : 2;
        long long chunks = soak ? Ival(aA.at(0)) : 1, n = Ival(aA.at(soak ? 1 : 0));
        ShiftRegister &srg = *O(aA.at(soak ? 2 : 1)).sr;
        bool send = soak && aA.at(3) == "send";
        std::vector<ControlChannel *> chans;
        for (size_t k = at; k < aA.size(); ++k) chans.push_back(O(aA[k]).ctl.get());
        std::vector<double> last;
        for (auto *c : chans) last.push_back(c->GetValue());
        std::vector<long long> changes(chans.size(), 0);
        double total = 0.0;
        std::string rss;
        for (long long chunk = 0; chunk < chunks; ++chunk) {
            total += Passes(chunk * n, n, srg, chans, last, changes, send);
            if (!soak) continue;
            gClib.mCalls.clear();  // the fake's call log, not the code under test
            std::ifstream statm("/proc/self/statm");
            long long size = 0, resident = 0;
            statm >> size >> resident;
            rss += (rss.empty() ? "" : " ") + std::to_string(resident * ::sysconf(_SC_PAGE_SIZE) / 1024);
        }
        if (soak)
            std::fprintf(stderr, "soak c++: %lld x %lld passes (%.1f h at 1 kHz), RSS KB: %s\n", chunks, n,
                         static_cast<double>(chunks * n) / 3.6e6, rss.c_str());
        else
            std::fprintf(stderr, "bench c++: %lld passes, %zu channels: %.2f us/pass\n", n, chans.size(),
                         total / static_cast<double>(n) * 1e6);
        std::vector<Value> out;
        for (size_t j = 0; j < chans.size(); ++j) out.push_back(Value::Of({I(changes[j]), F(last[j])}));
        Put(Value::Of(out));
    }
    else if (aOp == "file.bytes") {
        std::string hex, data;
        for (size_t k = 1; k < aA.size(); ++k) hex += aA[k];
        for (size_t k = 0; k + 1 < hex.size(); k += 2) data += static_cast<char>(std::stoi(hex.substr(k, 2), nullptr, 16));
        std::ofstream f(Path(aA.at(0)), std::ios::binary | std::ios::trunc);
        f << data;
    }
    else if (aOp == "ls") {
        DIR *d = ::opendir(Path(aA.at(0)).c_str());
        if (!d) { Emit("ls " + aA[0] + " missing"); return; }
        std::vector<std::string> names;
        while (dirent *e = ::readdir(d)) {
            std::string n = e->d_name;
            if (n != "." && n != "..") names.push_back(n);
        }
        ::closedir(d);
        std::sort(names.begin(), names.end());
        std::string joined;
        for (size_t k = 0; k < names.size(); ++k) joined += (k ? "," : "") + names[k];
        Emit("ls " + aA[0] + " " + joined);
    }
    else if (aOp == "fatal.on") { fatal::gEnabled = true; }
    else if (aOp == "fatal.off") { fatal::gEnabled = false; }
    else if (aOp == "stick.mounted") { mStickMounted = aA.at(0) == "1"; }
    else if (aOp == "stick.mountable") { mStickMountable = aA.at(0) == "1"; }
    else if (aOp == "tf.read") { Put(Value::Text(Must(textfile::Read(Path(aA.at(0)))))); }
    else if (aOp == "tf.lines") {
        std::vector<Value> v;
        for (auto &l : Must(textfile::Lines(Path(aA.at(0))))) v.push_back(Value::Text(l));
        Put(Value::Of(v));
    }
    else if (aOp == "tf.instrument") {
        auto i = fatal::InstrumentOf(Path(aA.at(0)));
        Put(i ? Value::Of({Value::Text(i->first), Value::Text(i->second)}) : Value());
    }
    else if (aOp == "mkdir") { ::mkdir(Path(aA.at(0)).c_str(), 0777); }
    else if (aOp == "rmdir") { std::system(("rm -rf '" + Path(aA.at(0)) + "'").c_str()); }
    // --- nebio.cpp ---------------------------------------------------------------
    else if (aOp.rfind("n.", 0) == 0) { NebioOp(aOp.substr(2), aA); }
    // --- inputs.cpp: the GPIO inputs and the shift register ---------------------
    else if (aOp == "sw.new") { mObjs[aA.at(0)].sw = std::make_unique<Switch>(Ival(aA.at(1))); }
    else if (aOp == "sr.new") { mObjs[aA.at(0)].sr = std::make_unique<ShiftRegister>(); }
    // --- control.cpp -------------------------------------------------------------
    else if (aOp == "hyst") { Put(AddHysteresis(ToFloat(Val(aA.at(0))), ToFloat(Val(aA.at(1))), ToFloat(Val(aA.at(2))))); }
    else if (aOp == "control.reload") {
        if (aA.at(0) == "none") std::remove(Path("nebulae.opt").c_str());
        else WriteFile("nebulae.opt", aA, 0);
        ReloadControlDefaults("./nebulae.opt");
    }
    else if (aOp == "adc.new") {
        need(7);
        mObjs[aA[0]].data = std::make_unique<AdcData>(Ival(aA[1]), Ival(aA[2]), aA[3], ToFloat(Val(aA[4])), ToFloat(Val(aA[5])), ToFloat(Val(aA[6])));
    }
    else if (aOp == "hyb.new") {
        need(6);
        mObjs[aA[0]].data = std::make_unique<HybridData>(Ival(aA[1]), aA[2], ToFloat(Val(aA[3])), ToFloat(Val(aA[4])), ToFloat(Val(aA[5])));
    }
    else if (aOp == "st.new") { mObjs[aA.at(0)].data = std::make_unique<StaticData>(ToFloat(Val(aA.at(1)))); }
    else if (aOp == "raw.new") { mObjs[aA.at(0)].data = std::make_unique<RawEncoderData>(aA.at(1)); }
    else if (aOp == "comm.new") { mObjs[aA.at(0)].comm = std::make_unique<CommChannel>(mCs.get(), aA.at(1)); }
    else if (aOp == "ctl.new") {
        need(4);
        ControlChannel::Options opt;
        for (size_t k = 4; k < aA.size(); ++k) {
            size_t eq = aA[k].find('=');
            std::string key = aA[k].substr(0, eq), v = aA[k].substr(eq + 1);
            if (key == "sr") opt.sr = O(v).sr.get();
            else if (key == "config") {
                size_t c = v.find(',');
                opt.config = std::vector<std::string>{v.substr(0, c)};
                if (c != std::string::npos) opt.config->push_back(v.substr(c + 1));
            }
            else if (key == "longtouch_cb") opt.longtouchCb = LtCb(aA[1]);
            else if (key == "data_channel") opt.dataChannel = static_cast<int>(ToInt(Val(v)));
            else if (key == "gate_pin") opt.gatePin = static_cast<int>(ToInt(Val(v)));
            else if (key == "button_pin") opt.buttonPin = static_cast<int>(ToInt(Val(v)));
            else if (key == "minimum") opt.minimum = ToFloat(Val(v));
            else if (key == "maximum") opt.maximum = ToFloat(Val(v));
            else if (key == "cvchn") opt.cvchn = static_cast<int>(ToInt(Val(v)));
            else throw ScenarioError("TypeError", "unexpected keyword " + key);
        }
        mObjs[aA[0]].ctl = std::make_unique<ControlChannel>(mCs.get(), aA[1], ToFloat(Val(aA[2])), aA[3], opt);
    }
    else if (aOp == "ctl.chan") { Put(O(aA.at(0)).ctl->ChannelValue()); }
    else if (aOp == "calib") { WriteFile("calibration_data.txt", aA, 0); }
    else if (aOp == "calib.collect") {
        CalibrationCollector c;
        c.mMountfs = "";
        c.mEnv.settingsDir = mDir + "/";
        c.Collect(Path(aA.at(0)));
    }
    else if (aOp == "calib.none") { std::remove(Path("calibration_data.txt").c_str()); }
    // --- digitaldata.cpp ---------------------------------------------------------
    else if (aOp == "dd.new") {
        need(12);
        ShiftRegister *sr = mObjs.count(aA[5]) ? mObjs[aA[5]].sr.get() : nullptr;
        mObjs[aA[0]].data = std::make_unique<DigitalData>(
            aA[1], Ival(aA[2]), Ival(aA[3]), Ival(aA[4]), sr, aA[6], aA[7], ToFloat(Val(aA[8])),
            aA[9] == "1" ? LtCb(aA[1]) : std::function<void()>(), Ival(aA[10]), ToFloat(Val(aA[11])));
    }
    // --- encoderpages.cpp --------------------------------------------------------
    else if (aOp == "scale") { Put(Scale(ToFloat(Val(aA.at(0))), ToFloat(Val(aA.at(1))), ToFloat(Val(aA.at(2))), aA.at(3))); }
    else if (aOp == "pulse") { Put(Pulse(ToFloat(Val(aA.at(0))))); }
    else if (aOp == "pg.new") {
        need(7);
        double step = aA.size() > 7 ? ToFloat(Val(aA[7])) : kPageStep;
        mObjs[aA[0]].pg = std::make_unique<Page>(aA[1], aA[2], ToFloat(Val(aA[3])), ToFloat(Val(aA[4])), aA[5], ToFloat(Val(aA[6])), step);
    }
    else if (aOp == "pg.value") { Put(O(aA.at(0)).pg->value); }
    else if (aOp == "ep.new") {
        need(4);
        std::vector<Page *> pages;
        if (aA[2] != "-") {
            size_t start = 0;
            while (true) {
                size_t c = aA[2].find(',', start);
                pages.push_back(O(aA[2].substr(start, c == std::string::npos ? std::string::npos : c - start)).pg.get());
                if (c == std::string::npos) break;
                start = c + 1;
            }
        }
        std::optional<std::string> target;
        if (aA[3] != "None") target = aA[3];
        std::optional<Colour> hold;
        if (aA.size() > 4) {
            Colour c{};
            std::istringstream in(aA[4]);
            std::string x;
            for (int k = 0; k < 3 && std::getline(in, x, ','); ++k) c[k] = static_cast<int>(*ParseInt(x));
            hold = c;
        }
        mObjs[aA[0]].ep = std::make_unique<EncoderPages>(aA[1], pages, target, hold);
    }
    else if (aOp == "ep.outputs") {
        std::vector<Value> out;
        for (auto &kv : O(aA.at(0)).ep->Outputs(ToFloat(Val(aA.at(1))))) out.push_back(L({S(kv.first), F(kv.second)}));
        Put(L(out));
    }
    else if (aOp == "ep.state") {
        EncoderPages &p = *O(aA.at(0)).ep;
        std::vector<Value> values;
        for (auto *pg : p.mPages) values.push_back(F(pg->value));
        Put(L({I(static_cast<long long>(p.mCurrent)), p.mCvTarget ? S(*p.mCvTarget) : Value(),
               p.mCandidate ? S(*p.mCandidate) : Value(), L(values)}));
    }
    else if (aOp == "ps.new") { mObjs[aA.at(0)].ps = std::make_unique<PageState>(Path(aA.at(1))); }
    else if (aOp == "ps.load") { O(aA.at(0)).ps->Load(PagesMap(aA.at(1))); }
    else if (aOp == "ps.save") { O(aA.at(0)).ps->Save(PagesMap(aA.at(1))); }
    else if (aOp == "ps.changed") { O(aA.at(0)).ps->Changed(ToFloat(Val(aA.at(1)))); }
    else if (aOp == "ps.saveIfDue") { O(aA.at(0)).ps->SaveIfDue(ToFloat(Val(aA.at(1))), PagesMap(aA.at(2))); }
    else if (aOp == "ps.dirty") { Put(O(aA.at(0)).ps->mDirtyTime); }
    // --- settings.cpp ------------------------------------------------------------
    else if (aOp == "cfgdata") {
        if (aA.at(0) == "None") mCfgdata = nullptr;
        else {
            mCfgdatas.push_back(std::make_unique<ConfigBlock>());  // a SettingManager keeps its block
            mCfgdata = mCfgdatas.back().get();
            // key=L:a,b: the texts after the key.
            for (auto &item : aA) {
                size_t eq = item.find('=');
                std::vector<std::string> texts;
                for (auto &v : Val(item.substr(eq + 1)).mList) texts.push_back(v.mS);
                (*mCfgdata)[item.substr(0, eq)] = texts;
            }
        }
    }
    else if (aOp == "set.new") {
        auto s = std::make_unique<SettingManager>(mCfgdata);
        s->mFilepath = mDir + "/";
        mObjs[aA.at(0)].set = std::move(s);
    }
    else if (aOp == "set.lines") {
        std::vector<Value> l;
        for (auto &x : O(aA.at(0)).set->mLines) l.push_back(S(x));
        Put(L(l));
    }
    else if (aOp == "set.maps") {
        SettingManager &s = *O(aA.at(0)).set;
        for (auto *d : {&s.mSavedSettings, &s.mDefaultSettings, &s.mMutableSettings}) {
            if (d == &s.mMutableSettings) s.Mutable();
            std::vector<Value> items;
            for (auto &kv : d->Items()) items.push_back(L({S(kv.first), S(kv.second.Str())}));
            Put(L(items));
        }
    }
    // --- wavewriter.cpp ----------------------------------------------------------
    else if (aOp == "wav.new") {
        mObjs[aA.at(0)].wav = MakeWriter();
    }
    else if (aOp == "wav.pcm16") { O(aA.at(0)).wav->mPcm16 = aA.at(1) == "1"; }
    else if (aOp == "wav.write") {
        need(4);
        std::vector<double> left, right;
        WaveData(aA[3], static_cast<size_t>(Ival(aA[2])), left, right);
        if (aA.size() > 4) right.resize(static_cast<size_t>(Ival(aA[4])));
        WaveWriter &w = *O(aA[0]).wav;
        Put(B(w.WriteStereoWaveFile(left, right, ToFloat(Val(aA[1])))));
        Put(I(w.mNumWritten));
    }
    // --- nebmixer.cpp ------------------------------------------------------------
    else if (aOp == "mx.reset") {
        mAsound = std::make_unique<FakeAsound>(*this);
        nebmixer::SetAsound(aA.at(0) == "lib" ? mAsound.get() : nullptr);
        nebmixer::ResetForTests();
    }
    else if (aOp == "mx.fail") { mAsound->mFail.insert(aA.at(0)); }
    else if (aOp == "mx.nohandle") { mAsound->mNohandle.insert(aA.at(0)); }
    else if (aOp == "mx.init") { Put(B(nebmixer::Init())); }
    else if (aOp == "mx.remove") { Put(B(nebmixer::Remove())); }
    else if (aOp == "mx.enable") { nebmixer::Enable(); Put(Value()); }
    else if (aOp == "mx.disable") { nebmixer::Disable(); Put(Value()); }
    else if (aOp == "mx.inputLevel") { nebmixer::InputLevel(ToFloat(Val(aA.at(0)))); Put(Value()); }
    // --- nebconfig.cpp ports, nebio.cpp sclang -----------------------------------
    else if (aOp == "sc.const") { Put(L({I(kSclangPort), I(kListenPort), I(kPdPort)})); }
    else if (aOp == "sc.wait") {
        Put(B(nebio::WaitReady(kScEngine, Val(aA.at(0)).Number())));
        Put(F(gFakeClock.mT));
    }
    // --- configsettings.cpp ------------------------------------------------------
    else if (aOp == "cmdline.nohlt") { mCmdlineNohlt = aA.at(0) == "1"; }
    else if (aOp == "cfg.new") {
        auto c = std::make_unique<ConfigSettings>();
        c->mRunInBackgroundHook = [this](const ConfigJob &aJob) {
            std::string text;
            for (size_t k = 0; k < aJob.command.size(); ++k) text += (k ? " " : "") + aJob.command[k];
            Emit("bg " + (aJob.command.empty() ? std::string("_syncCmdline") : text));
        };
        mObjs[aA.at(0)].cfg = std::move(c);
    }
    else if (aOp == "cfg.props") {
        ConfigSettings &c = *O(aA.at(0)).cfg;
        Put(L({S(c.PowerRegulator()), B(c.NoPwm()), B(c.LedStagger()), B(c.ServicesQuiet()), B(c.WifiOn()),
               F(c.LedDim()), S(c.LogLevelName()), I(c.NebioScanHz()), I(c.NebioDigitalHz()), I(c.NebioAdcHz()),
               B(c.NebioFastGpio()), I(c.CsoundRtPriority()), B(c.GateInterrupts()), F(c.GateHoldoffMs())}));
    }
    else if (aOp == "cfg.needsRestart") { Put(B(O(aA.at(0)).cfg->PowerNeedsRestart())); }
    else if (aOp == "cfg.checked" || aOp == "cfg.writeRequest") {
        std::map<std::string, std::string> kv;
        for (auto &item : aA) {
            size_t eq = item.find('=');
            kv[item.substr(0, eq)] = eq == std::string::npos ? "" : item.substr(eq + 1);
        }
        auto r = aOp == "cfg.checked" ? config::CheckedRequest(kv) : WebWriteRequest(kv);
        std::vector<Value> items;
        for (auto &x : r) items.push_back(L({S(x.first), S(x.second)}));
        Put(L(items));
    }
    else if (aOp == "cfg.takeRequest") {
        std::vector<Value> items;
        for (auto &x : config::TakeRequest()) items.push_back(L({S(x.first), S(x.second)}));
        Put(L(items));
    }
    else if (aOp == "cfg.holdoff") {
        auto h = config::Holdoff(Text(Val(aA.at(0))));
        Put(h ? F(*h) : Value());
    }
    else if (aOp == "cfg.combo") {
        auto combo = config::ParseButtonCombo(aA.empty() ? "" : aA.at(0));
        Put(combo ? S(*combo) : Value());
    }
    else if (aOp == "config.combo") { Put(B(TheConfigSettings().SetButtonCombo(aA.at(0)))); }
    else if (aOp == "config.selectorCombo") { Put(B(TheConfigSettings().SetSelectorCombo(aA.at(0)))); }
    else if (aOp == "config.runAsJack") { TheConfigSettings().SetRunAsJack(Val(aA.at(0)).Truthy()); }
    // live.kernelMissing 1: the Pi would not run the live kernel (PiHost's check).
    else if (aOp == "live.kernelMissing") {
        bool missing = Val(aA.at(0)).Truthy();
        live::gKernelMissing = [missing](const std::string &) { return missing; };
    }
    // config.live live_mode=on live_period=32 ...: over the current live settings.
    else if (aOp == "config.live") {
        std::map<std::string, std::string> values;
        for (auto &kv : aA) {
            size_t eq = kv.find('=');
            if (eq != std::string::npos) values[kv.substr(0, eq)] = kv.substr(eq + 1);
        }
        TheConfigSettings().SetLive(live::Read(values, TheConfigSettings().Live()));
    }
    else if (aOp == "cfg.rate") { Put(I(config::Rate(Text(Val(aA.at(0))), ToInt(Val(aA.at(1)))))); }
    else if (aOp == "cfg.syncCmdline") {
        if (!O(aA.at(0)).cfg->SyncCmdline()) throw ScenarioError("Error", "failed");
    }
    else if (aOp == "cfg.setNebioRates") {
        std::vector<std::optional<long long>> v;
        for (size_t k = 1; k < aA.size(); ++k) {
            Value x = Val(aA[k]);
            v.push_back(x.IsNone() ? std::nullopt : std::optional<long long>(ToInt(x)));
        }
        while (v.size() < 3) v.push_back(std::nullopt);
        auto [s, d, ad] = O(aA.at(0)).cfg->SetNebioRates(v[0], v[1], v[2]);
        Put(L({I(s), I(d), I(ad)}));
    }
    // --- nebulae.cpp: starting, switching and stopping instruments ---------------
    else if (aOp == "logs") {
        mLogs = aA.at(0) == "1";
        Logger::SetRootLevel(mLogs ? INFO : CRITICAL);
    }
    else if (aOp == "neb.new") {
        mNeb.reset();
        gInstrDirs = {{"instr", {Path("instr") + "/", ".instr"}},
                      {"supercollider", {Path("sc") + "/", ".scd"}},
                      {"puredata", {Path("pd") + "/", ".pd"}},
                      {"programs", {Path("prog") + "/", ".prog"}}};
        scripts::gFirmwareDir = Path("nebscripts") + "/";
        TheConfigSettings().mRunInBackgroundHook = [this](const ConfigJob &aJob) {
            Emit("bg " + FakeHost::Words(aJob.command));
        };
        ui::gPopen = [this](const std::vector<std::string> &aCmd) { Emit("popen " + FakeHost::Words(aCmd)); };
        scripts::gUserDir = Path("userscripts") + "/";
        scripts::gPopen = [this](const std::vector<std::string> &aCmd) {
            Emit("script " + FakeHost::Words(aCmd));
            return std::make_shared<DoneProcess>();
        };
        scripts::gRunStatus = [this](const std::vector<std::string> &aCmd, double) {
            Emit("script status " + FakeHost::Words(aCmd));
            return std::optional<int>(0);
        };
        scripts::gStartThread = [](std::function<void()> aTarget) { aTarget(); };
        if (!mHost) {
            mHost = std::make_unique<FakeHost>();
            mHost->mDir = mDir;
            mHost->mEmit = [this](const std::string &aLine) { Emit(aLine); };
            mHost->mEnv = [this] {
                mNebWriter = MakeWriter();
                HandlerEnv env;
                env.settingsDir = mDir + "/";
                env.writer = mNebWriter.get();
                env.runWorker = [](const std::function<void()> &aWork) { aWork(); };
                return env;
            };
        }
        mNeb = std::make_unique<Nebulae>(*mHost);
        Put(L({S(mNeb->mNewBank), S(mNeb->mNewInstr)}));
    }
    else if (aOp == "calls.quiet") { gClib.mQuiet = aA.at(0) == "1"; }
    else if (aOp == "neb.bench") {
        // n passes, the knobs and CV moving (not with "still"); the time per pass to stderr.
        long long n = Ival(aA.at(0));
        bool still = aA.size() > 1 && aA[1] == "still";  // knobs and CV not moving
        auto t0 = std::chrono::steady_clock::now();
        for (long long i = 0; i < n; ++i) {
            gFakeClock.mT += 0.0025;
            if (!still)
                for (int k = 0; k < 16; ++k) gClib.mAdc[k] = static_cast<int>((i * 37 + k * 101) % 4096);
            nebio::Snapshot();
            mNeb->Step();
        }
        double us = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / n * 1e6;
        std::fprintf(stderr, "neb.bench: %lld passes, %.2f us/pass\n", n, us);
    }
    else if (aOp == "encid") { gClib.mEncIds[Ival(aA.at(0))] = Ival(aA.at(1)); }
    else if (aOp == "turn") {
        for (size_t k = 1; k < aA.size(); ++k) gClib.mTurns[Ival(aA[0])].push_back(Ival(aA[k]));
    }
    else if (aOp == "host.csoundFails") { mHost->mCsoundFails = Ival(aA.at(0)); }
    else if (aOp == "host.playing") { mHost->mPlaying = aA.at(0) == "1"; }
    else if (aOp == "host.proc") { mHost->mProcAlive = aA.at(0) == "1"; }
    else if (aOp == "host.port") { mHost->mPortBusy = aA.at(0) == "1"; }
    else if (aOp == "host.rates") {
        mHost->mRates.clear();
        for (auto &r : aA) mHost->mRates.push_back(Ival(r));
    }
    else if (aOp == "neb.bank") { mNeb->StartBank(aA.at(0), aA.at(1)); }
    else if (aOp == "neb.load") { mNeb->Load(aA.at(0), aA.at(1)); }
    else if (aOp == "neb.step") {
        for (int k = 0, n = aA.empty() ? 1 : Ival(aA[0]); k < n; ++k) {
            gFakeClock.mT += 0.0025;
            nebio::Snapshot();
            if (!mNeb->Step()) {
                Emit("neb ended");
                break;
            }
        }
    }
    else if (aOp == "neb.stop") { mNeb->Stop(); }
    else if (aOp == "neb.static") {
        auto v = mNeb->Handler()->GetStaticVal(aA.at(0));
        Put(v ? F(*v) : Value());
    }
    else if (aOp == "neb.inputLevel") { Put(F(mNeb->Handler()->mInTicks)); }
    else if (aOp == "neb.q") {
        ControlHandler *h = mNeb->Handler();
        std::string kind = !h                                          ? "none"
                           : dynamic_cast<SCControlHandler *>(h)      ? "sc"
                           : dynamic_cast<PDControlHandler *>(h)      ? "pd"
                           : dynamic_cast<ProgControlHandler *>(h)    ? "prog"
                           : dynamic_cast<CsoundControlHandler *>(h)  ? "csound"
                                                                      : "other";
        Put(L({S(mNeb->mNewBank), S(mNeb->mNewInstr), S(mNeb->mCurrentInstr), S(kind),
               B(mNeb->GetUserInterface() != nullptr)}));
    }
    // --- classlogger.cpp ---------------------------------------------------------
    else if (aOp == "log.priority") { Put(I(JournalPriority(Ival(aA.at(0))))); }
    else if (aOp == "log.format") {
        need(5);
        std::string msg = aA[3];
        for (auto &c : msg)
            if (c == '|') c = '\n';
        Put(S(JournalFormat(Ival(aA[0]), aA[1], Ival(aA[2]), msg, aA[4] == "1")));
    }
    // --- nconfig.cpp -------------------------------------------------------------
    else if (aOp == "ini.new") {
        auto &ini = mObjs[aA.at(0)].ini = std::make_unique<NConfig>();
        Put(ini->Error().empty() ? Value() : S(ini->Error()));
    }
    else if (aOp == "ini.get") {
        auto v = O(aA.at(0)).ini->GetValue(aA.at(1), aA.at(2));
        Put(v ? S(*v) : Val(aA.at(3)));
    }
    // --- nebconfig.cpp -----------------------------------------------------------
    // Every instrument of the repository: read, and its block asked for what
    // Nebulae asks at a start. Only the files that fail are in the trace.
    else if (aOp == "nc.repo") {
        namespace fs = std::filesystem;
        std::vector<std::string> bad;
        for (const char *top : {"Code/instr", "Code/pd", "Instruments", "Programs", "Supercollider"}) {
            std::error_code ec;
            for (auto &e : fs::recursive_directory_iterator(gRepo + "/" + top, ec)) {
                std::string ext = e.path().extension().string();
                if (!e.is_regular_file() || (ext != ".instr" && ext != ".scd" && ext != ".pd" && ext != ".prog"))
                    continue;
                std::string rel = e.path().string().substr(gRepo.size() + 1);
                std::string error;
                auto read = NebConfig::ReadFile(e.path().string(), &error);
                if (!read) {
                    bad.push_back(rel + ": " + error);
                    continue;
                }
                const NebConfig &c = *read;
                c.Kernel();
                std::vector<std::string> errors;
                if (!c.BlockSize(&error) || !c.NPeriods(&error) || !c.SampleRate(&error) ||
                    !c.OscPort(ext == ".pd" ? kPdPort : kProgPort, &error) ||
                    // Only the engine banks use it (StartEngine); Csound reads sr itself.
                    (ext != ".instr" && !c.OutputPeriod(&error))) {
                    bad.push_back(rel + ": " + error);
                    continue;
                }
                for (auto &m : c.SendBindings().second) errors.push_back(m);
                for (auto &m : c.PageSpecs().second) errors.push_back(m);
                for (auto &m : c.HoldPages().second) errors.push_back(m);
                c.CvTargets();
                for (auto &m : errors) bad.push_back(rel + ": " + m);
            }
        }
        std::sort(bad.begin(), bad.end());
        for (auto &b : bad) Emit("BAD " + b);
        Emit("repo instruments checked");
    }
    // --- conductor.cpp, filehandler.cpp ------------------------------------------
    else if (aOp == "fh.new") {
        mObjs[aA.at(0)].fh = std::make_unique<FileHandler>(Path(aA.at(1)) + "/", std::vector<std::string>(aA.begin() + 2, aA.end()));
    }
    else if (aOp == "fh.q") {
        FileHandler &h = *O(aA.at(0)).fh;
        std::vector<Value> names;
        for (auto &f : h.mFiles) names.push_back(S(f.substr(f.find_last_of('/') + 1)));
        Put(L({L(names), I(h.mFileCount), Strs(h.GetFileNames()), F(RoundDecimals<6>(h.mTotalsize))}));
    }
    else if (aOp == "fh.name") {
        auto n = O(aA.at(0)).fh->GetFilename(ToInt(Val(aA.at(1))));
        Put(n.empty() ? Value() : S(n));
    }
    else if (aOp == "fh.index") {
        auto i = O(aA.at(0)).fh->GetIndex(aA.at(1));
        Put(i < 0 ? Value() : I(i));
    }
    else if (aOp == "cd.new") {
        auto c = std::make_unique<Conductor>();
        c->mDir = Path(aA.at(1)) + "/";
        c->mLogPath = Path(aA.at(2));
        mObjs[aA.at(0)].cd = std::move(c);
    }
    else if (aOp == "cd.gen") {
        O(aA.at(0)).cd->RefreshFileHandler();
        O(aA.at(0)).cd->GenerateOrc(aA.at(1), aA.at(2), *O(aA.at(3)).nc);
    }
    else if (aOp == "cd.q") {
        Conductor &c = *O(aA.at(0)).cd;
        auto hide = [this](std::string aS) {
            for (size_t at; (at = aS.find(mDir)) != std::string::npos;) aS.replace(at, mDir.size(), "<dir>");
            return aS;
        };
        std::ifstream f(c.mLogPath, std::ios::binary);
        std::string logged((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        std::vector<Value> block;
        for (auto &[key, texts] : c.GetConfigBlock()) block.push_back(L({S(key), Strs(texts)}));
        Put(L({S(hide(c.mCurOrc)), S(hide(c.mCurSco)), I(c.NumFiles()), L(block), S(hide(logged))}));
    }
    else if (aOp == "nc.new") { mObjs[aA.at(0)].nc = std::make_unique<NebConfig>(Must(NebConfig::ReadFile(Path(aA.at(1))))); }
    else if (aOp == "nc.entries") {
        std::vector<Value> l;
        for (auto &[key, texts] : O(aA.at(0)).nc->AsConfigBlock()) l.push_back(L({S(key), Strs(texts)}));
        Put(L(l));
    }
    else if (aOp == "nc.pages") {
        auto [pages, errors] = O(aA.at(0)).nc->PageSpecs();
        Put(PageSpecs(pages));
        Put(Strs(errors));
    }
    else if (aOp == "nc.holds") {
        auto [holds, errors] = O(aA.at(0)).nc->HoldPages();
        std::vector<Value> l;
        for (auto &[layer, encs] : holds) l.push_back(L({S(layer), PageSpecs(encs)}));
        Put(L(l));
        Put(Strs(errors));
    }
    else if (aOp == "nc.addresses") { Put(Strs(O(aA.at(0)).nc->Addresses())); }
    else if (aOp == "nc.cv") {
        std::vector<Value> l;
        for (auto &[e, t] : O(aA.at(0)).nc->CvTargets()) l.push_back(L({S(e), t ? S(*t) : Value()}));
        Put(L(l));
    }
    else if (aOp == "nc.send") {
        auto [bindings, errors] = O(aA.at(0)).nc->SendBindings();
        std::vector<Value> l;
        for (auto &b : bindings) l.push_back(L({S(b.control), S(b.path), F(b.lo), F(b.hi), S(b.curve)}));
        Put(L(l));
        Put(Strs(errors));
    }
    else if (aOp == "nc.entry") {
        auto *e = O(aA.at(0)).nc->Entry(aA.at(1));
        Put(e ? Strs(*e) : Value());
    }
    // --- controlhandler*.cpp, .h ------------------------------------------------
    else if (aOp == "h.new") {
        Obj &ob = mObjs[aA.at(0)];
        ob.h.reset();
        ob.ncBlock.reset();
        if (aA.at(5) != "None") ob.ncBlock = std::make_unique<ConfigBlock>(O(aA[5]).nc->AsConfigBlock());
        ob.hWriter = MakeWriter();
        HandlerEnv env;
        env.settingsDir = mDir + "/";
        env.writer = ob.hWriter.get();
        env.runWorker = [this](const std::function<void()> &aWork) {
            try {
                aWork();
            } catch (const ScenarioError &e) {
                Emit("thread E:" + e.mType);
            } catch (const std::out_of_range &) {
                Emit("thread E:IndexError");
            }
        };
        Csound *cs = mCs.get();
        try {
            if (aA.at(1) == "prog" || aA.at(1) == "pd") {
                // As Nebulae::OscPort(): the block's oscport, else the bank's default.
                int port = aA.at(1) == "pd" ? kPdPort : kProgPort;
                if (aA.at(5) != "None") port = O(aA[5]).nc->OscPort(port).value_or(port);
                if (aA.at(1) == "pd")
                    ob.h = std::make_unique<PDControlHandler>(cs, Ival(aA.at(2)), ob.ncBlock.get(), aA.at(3), aA.at(4), port, env);
                else
                    ob.h = std::make_unique<ProgControlHandler>(cs, Ival(aA.at(2)), ob.ncBlock.get(), aA.at(3), aA.at(4), port, env);
            }
            else if (aA.at(1) == "base")
                ob.h = std::make_unique<CsoundControlHandler>(cs, Ival(aA.at(2)), ob.ncBlock.get(), aA.at(3), aA.at(4), env);
            else if (aA.at(1) == "sc") {
                auto h = std::make_unique<SCControlHandler>(cs, Ival(aA.at(2)), ob.ncBlock.get(), aA.at(3), aA.at(4), env);
                h->mUdpTables = {Path("proc_udp"), Path("proc_udp6")};
                ob.h = std::move(h);
            }
            else
                throw ScenarioError("KeyError", aA[1]);
        } catch (...) {
            mObjs.erase(aA[0]);  // as Python, which never binds the name
            throw;
        }
    }
    else if (aOp == "h.setConfig") {
        // The targets its engine would give it (Nebulae::StartEngine).
        EncoderControlHandler &h = Enc(aA.at(0));
        const NebConfig &nc = *O(aA.at(1)).nc;
        if (dynamic_cast<SCControlHandler *>(&h))
            h.SetTargets(ScTargets(nc));
        else if (dynamic_cast<PDControlHandler *>(&h))
            h.SetTargets(PdTargets(h.mOscPort));
        else if (dynamic_cast<ProgControlHandler *>(&h))
            h.SetTargets(ProgramTargets(h.mCurrentInstr, h.mOscPort));
        h.SetConfig(nc, Path(aA.at(2)));
    }
    else if (aOp == "h.state") {
        ControlHandler &h = *O(aA.at(0)).h;
        std::vector<Value> flags;
        for (auto &[k, v] : h.mEditFunctionFlag) flags.push_back(L({S(k), B(v)}));
        Put(L({S(ModeName(h.mControlMode)), S(ModeName(h.mPrevControlMode)), I(h.mInstrSelIdx), B(h.mPrepModeChange),
               F(h.mStaticFileIdx), F(h.mInTicks), B(h.mWritingBuffer), B(h.mBufferFailure), L(flags)}));
    }
    else if (aOp == "h.enc") {
        EncoderControlHandler &h = Enc(aA.at(0));
        std::vector<Value> sent;
        for (auto &[k, v] : h.mPageSent) sent.push_back(L({S(k), F(v)}));
        Put(L({h.mHoldActive ? S(*h.mHoldActive) : Value(), I(h.ComboLayer()), B(h.mCvAssign), L(sent),
               B(h.mRawReady)}));
    }
    else if (aOp == "h.chans") {
        ControlHandler &h = *O(aA.at(0)).h;
        std::vector<Value> c, alt;
        for (auto *chn : h.mChannels) c.push_back(L({S(chn->mName), S(chn->mSource), F(chn->GetValue())}));
        for (auto *chn : h.mAltchannels) alt.push_back(L({S(chn->mName), F(chn->GetValue())}));
        Put(L(c));
        Put(L(alt));
    }
    else if (aOp == "h.pages") {
        std::vector<Value> l;
        for (auto &[k, p] : Enc(aA.at(0)).AllPages()) {
            std::vector<Value> values;
            for (auto *pg : p->mPages) values.push_back(F(pg->value));
            Value hold = p->mHold ? L({I((*p->mHold)[0]), I((*p->mHold)[1]), I((*p->mHold)[2])}) : Value();
            l.push_back(L({S(k), I(static_cast<long long>(p->mCurrent)), p->mCvTarget ? S(*p->mCvTarget) : Value(),
                           p->mCandidate ? S(*p->mCandidate) : Value(), L(values), hold}));
        }
        Put(L(l));
    }
    else if (aOp == "h.prog") {
        auto *h = dynamic_cast<EncoderControlHandler *>(O(aA.at(0)).h.get());
        if (!h) throw ScenarioError("AttributeError", aA[0]);
        Put(L({I(h->mOscPort), h->mSpeedLeds ? S(*h->mSpeedLeds) : Value(), Strs(h->mRefused), OscSent(*h), OscBindings(*h)}));
    }
    else if (aOp == "h.sc") {
        SCControlHandler &h = Sc(aA.at(0));
        std::vector<std::pair<std::string, int>> buses;
        for (auto &spec : h.mTargets)
            if (spec.name == "scsynth") buses = spec.buses;
        std::sort(buses.begin(), buses.end());
        std::vector<Value> busList;
        for (auto &[k, bus] : buses) busList.push_back(L({S(k), I(bus)}));
        Put(L({L(busList), S(h.mScRoutes), Strs(h.mRefused), h.mSpeedLeds ? S(*h.mSpeedLeds) : Value(), OscSent(h), OscBindings(h)}));
    }
    else if (aOp == "h.pd") {
        auto *h = dynamic_cast<PDControlHandler *>(O(aA.at(0)).h.get());
        if (!h) throw ScenarioError("AttributeError", aA[0]);
        Put(OscSent(*h));
    }
    else if (aOp == "h.rawChannels") {
        std::vector<Value> l;
        for (auto *chn : Enc(aA.at(0)).RawChannels()) l.push_back(S(chn->mName));
        Put(L(l));
    }
    // --- any method of an object -------------------------------------------------
    else {
        size_t dot = aOp.find('.');
        if (dot == std::string::npos) throw ScenarioError("ValueError", "unknown op " + aOp);
        MethodOp(aOp.substr(0, dot), aOp.substr(dot + 1), aA);
    }
}

void Runner::NebioOp(const std::string &aName, const std::vector<std::string> &aA) {
    std::vector<Value> v;
    for (auto &x : aA) v.push_back(Val(x));
    auto arg = [&](size_t aK) -> const Value & {
        if (aK >= v.size()) throw ScenarioError("TypeError", "missing argument");
        return v[aK];
    };
    auto str = [&](size_t aK) {
        if (arg(aK).mType != Value::Str) throw ScenarioError("TypeError", "not a str");
        return arg(aK).mS;
    };
    auto tuple3 = [&](std::tuple<int, int, int> aT) {
        return L({I(std::get<0>(aT)), I(std::get<1>(aT)), I(std::get<2>(aT))});
    };
    if (aName == "inputs") { nebio::Inputs(); Put(Value()); }
    else if (aName == "snapshot") Put(I(nebio::Snapshot()));
    else if (aName == "sr_bits") Put(I(nebio::SrBits()));
    else if (aName == "gpio_level") Put(I(nebio::GpioLevel(static_cast<int>(ToInt(arg(0))))));
    else if (aName == "adc_code") Put(I(nebio::AdcCode(static_cast<int>(ToInt(arg(0))), static_cast<int>(ToInt(arg(1))))));
    else if (aName == "adc_codes") {
        const int *c = nebio::AdcCodes();
        std::vector<Value> l;
        for (int k = 0; k < 16; ++k) l.push_back(I(c[k]));
        Put(L(l));
    }
    else if (aName == "encoder_id") Put(I(nebio::EncoderId(static_cast<int>(ToInt(arg(0))), static_cast<int>(ToInt(arg(1))))));
    else if (aName == "encoder_steps") Put(I(nebio::EncoderSteps(static_cast<int>(ToInt(arg(0))))));
    else if (aName == "encoder_raw") Put(B(nebio::EncoderRaw(str(0))));
    else if (aName == "engine_start_listener") { nebio::EngineStartListener(); Put(Value()); }
    else if (aName == "set_eol") { nebio::SetEol(arg(0).Truthy()); Put(Value()); }
    else if (aName == "set_input_rates") Put(tuple3(nebio::SetInputRates(static_cast<int>(ToInt(arg(0))), static_cast<int>(ToInt(arg(1))),
                                                                        static_cast<int>(ToInt(arg(2))))));
    else if (aName == "input_rates") Put(tuple3(nebio::InputRates()));
    else if (aName == "set_scan_jitter") { nebio::SetScanJitter(ToFloat(arg(0))); Put(Value()); }
    else if (aName == "set_scan_trigger") { nebio::SetScanTrigger(arg(0).Truthy()); Put(Value()); }
    else if (aName == "scan_trigger") { nebio::ScanTrigger(); Put(Value()); }
    else if (aName == "set_fast_gpio") Put(B(nebio::SetFastGpio(arg(0).Truthy())));
    else if (aName == "fast_gpio") Put(B(nebio::FastGpio()));
    else if (aName == "set_gate_interrupts") Put(B(nebio::SetGateInterrupts(arg(0).Truthy(), arg(1).Number())));
    else if (aName == "stats") Put(S(nebio::Stats()));
    else if (aName == "led_clear_engine") { nebio::LedClearEngine(); Put(Value()); }
    else if (aName == "ready_watch") { nebio::ReadyWatch(str(0)); Put(Value()); }
    else if (aName == "target_add") {
        auto form = ToInt(arg(2)) ? nebio::TargetForm::kBus : nebio::TargetForm::kPath;
        Put(B(nebio::TargetAdd(str(0), static_cast<int>(ToInt(arg(1))), form, str(3), str(4))));
    }
    else if (aName == "target_bus") Put(B(nebio::TargetBus(str(0), str(1), static_cast<int>(ToInt(arg(2))))));
    else if (aName == "target_remove") { nebio::TargetRemove(str(0)); Put(Value()); }
    else if (aName == "target_clear") { nebio::TargetClear(); Put(Value()); }
    else if (aName == "target_send") { nebio::TargetSend(str(0), str(1), ToFloat(arg(2))); Put(Value()); }
    else if (aName == "target_send_int") {
        nebio::TargetSendInt(str(0), str(1), static_cast<int>(ToInt(arg(2))));
        Put(Value());
    }
    else if (aName == "target_send_own_int") {
        nebio::TargetSendOwnInt(str(0), str(1), static_cast<int>(ToInt(arg(2))));
        Put(Value());
    }
    else if (aName == "target_send_own_strings") {
        std::vector<std::string> args;
        for (size_t k = 2; k < v.size(); ++k) args.push_back(str(k));
        nebio::TargetSendOwnStrings(str(0), str(1), args);
        Put(Value());
    }
    else if (aName == "target_encoder")
        Put(B(nebio::TargetEncoder(str(0), str(1), static_cast<nebio::EncoderUse>(ToInt(arg(2))))));
    else if (aName == "card_clip_count") Put(I(nebio::CardClipCount()));
    else if (aName == "last_error") Put(S(nebio::LastError()));
    else throw ScenarioError("AttributeError", aName);
}

void Runner::MethodOp(const std::string &aPrefix, const std::string &aM, const std::vector<std::string> &aA) {
    std::vector<Value> v;
    for (size_t k = 1; k < aA.size(); ++k) v.push_back(Val(aA[k]));
    auto arg = [&](size_t aK) -> const Value & {
        if (aK >= v.size()) throw ScenarioError("TypeError", "missing argument");
        return v[aK];
    };
    auto str = [&](size_t aK) {
        if (arg(aK).mType != Value::Str) throw ScenarioError("TypeError", "not a str");
        return arg(aK).mS;
    };
    auto none = [&] { Put(Value()); };
    Obj &ob = O(aA.at(0));
    if (aPrefix == "sw") {
        Switch &s = *ob.sw;
        if (aM == "update") { s.Update(); none(); }
        else if (aM == "q") Put(L({B(s.RisingEdge()), B(s.FallingEdge()), B(s.State()), B(s.PrevState())}));
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "sr") {
        ShiftRegister &s = *ob.sr;
        if (aM == "update") { s.Update(); none(); }
        else if (aM == "q") {
            int i = Ival(aA.at(1));
            Put(L({B(s.RisingEdge(i)), B(s.FallingEdge(i)), B(s.State(i)), B(s.PrevState(i))}));
        } else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "adc") {
        AdcData &d = Data<AdcData>(aA[0]);
        if (aM == "getValue") Put(d.GetValue());
        else if (aM == "getCV") Put(d.GetCv());
        else if (aM == "getPot") Put(d.GetPot());
        else if (aM == "setIgnoreHID") { d.SetIgnoreHid(arg(0).Truthy()); none(); }
        else if (aM == "setResistVal") { d.SetResistVal(ToFloat(arg(0))); none(); }
        else if (aM == "clearResistVal") { d.ClearResistVal(); none(); }
        else if (aM == "isResisting") Put(B(d.IsResisting()));
        else if (aM == "getRawPotValue") Put(d.GetRawPotValue());
        else if (aM == "getRawCVValue") Put(d.GetRawCvValue());
        else if (aM == "getPotValue") Put(d.GetPotValue());
        else if (aM == "getCVValue") Put(d.GetCvValue());
        else if (aM == "clipControl") Put(d.ClipControl(ToFloat(arg(0))));
        else if (aM == "setCVOffset") { d.SetCvOffset(ToFloat(arg(0))); none(); }
        else if (aM == "setValue") { d.SetValue(ToFloat(arg(0))); none(); }
        else if (aM == "convertRawCV") Put(F(AdcData::ConvertRawCv(arg(0).Number())));
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "hyb") {
        HybridData &d = Data<HybridData>(aA[0]);
        if (aM == "getValue") Put(d.GetValue());
        else if (aM == "setCVOffset") { d.SetCvOffset(ToFloat(arg(0))); none(); }
        else if (aM == "setIgnoreHID") { d.SetIgnoreHid(arg(0).Truthy()); none(); }
        else if (aM == "setValue") { d.SetValue(ToFloat(arg(0))); none(); }
        else if (aM == "getStaticVal") Put(d.GetStaticVal());
        else if (aM == "getRawCVValue") Put(d.GetRawCvValue());
        else if (aM == "getCVValue") Put(d.GetCvValue());
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "st") {
        StaticData &d = Data<StaticData>(aA[0]);
        if (aM == "getValue") Put(d.GetValue());
        else if (aM == "setValue") { d.SetValue(ToFloat(arg(0))); none(); }
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "raw") {
        RawEncoderData &d = Data<RawEncoderData>(aA[0]);
        if (aM == "getValue") Put(d.GetValue());
        else if (aM == "setValue") { d.SetValue(ToFloat(arg(0))); none(); }
        else if (aM == "setIgnoreHID") { d.SetIgnoreHid(arg(0).Truthy()); none(); }
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "comm") {
        CommChannel &c = *ob.comm;
        if (aM == "update") { c.Update(); none(); }
        else if (aM == "getState") Put(c.GetState());
        else if (aM == "risingEdge") Put(B(c.RisingEdge()));
        else if (aM == "fallingEdge") Put(B(c.FallingEdge()));
        else if (aM == "clearState") { c.ClearState(); none(); }
        else if (aM == "flag") Put(B(c.mRisingEdgeFlag));
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "ctl") {
        ControlChannel &c = *ob.ctl;
        if (aM == "setValue") { c.SetValue(ToFloat(arg(0))); none(); }
        else if (aM == "getValue") Put(c.GetValue());
        else if (aM == "getPrevValue") Put(c.GetPrevValue());
        else if (aM == "getPotValue") Put(c.GetPotValue());
        else if (aM == "getRawCVValue") Put(c.GetRawCvValue());
        else if (aM == "getCVValue") Put(c.GetCvValue());
        else if (aM == "getStaticVal") Put(c.GetStaticVal());
        else if (aM == "setCVOffset") { c.SetCvOffset(ToFloat(arg(0))); none(); }
        else if (aM == "setIgnoreNextButton") { c.SetIgnoreNextButton(); none(); }
        else if (aM == "setOutputPeriod") { c.SetOutputPeriod(ToFloat(arg(0))); none(); }
        else if (aM == "setMode") { c.SetMode(str(0), str(1)); none(); }
        else if (aM == "setModeChangeValue") { c.SetModeChangeValue(ToFloat(arg(0))); none(); }
        else if (aM == "clearResistVal") { c.ClearResistVal(); none(); }
        else if (aM == "isResisting") Put(B(c.IsResisting()));
        else if (aM == "hasChanged") Put(B(c.HasChanged()));
        else if (aM == "setIgnoreHID") { c.SetIgnoreHid(arg(0).Truthy()); none(); }
        else if (aM == "setIgnoreGate") { c.SetIgnoreGate(arg(0).Truthy()); none(); }
        else if (aM == "getTrigSource") Put(S(c.GetTrigSource()));
        else if (aM == "muteCSound") { c.MuteCSound(arg(0).Truthy()); none(); }
        else if (aM == "isCSoundMuted") Put(B(c.IsCSoundMuted()));
        else if (aM == "getLEDValue") Put(c.GetLedValue());
        else if (aM == "update") { c.Update(); none(); }
        else if (aM == "gatherOffset") Put(F(c.GatherOffset(str(0))));
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "dd") {
        DigitalData &d = Data<DigitalData>(aA[0]);
        if (aM == "getValue") Put(d.GetValue());
        else if (aM == "getLEDValue") Put(d.GetLedValue());
        else if (aM == "setIgnoreHID") { d.SetIgnoreHid(arg(0).Truthy()); none(); }
        else if (aM == "setIgnoreGate") { d.SetIgnoreGate(arg(0).Truthy()); none(); }
        else if (aM == "setValue") { d.SetValue(ToFloat(arg(0))); none(); }
        else if (aM == "setIncOrder") { d.SetIncOrder(static_cast<int>(ToInt(arg(0)))); none(); }
        else if (aM == "setIgnoreNextButton") { d.SetIgnoreNextButton(); none(); }
        else if (aM == "setOutputPeriod") { d.SetOutputPeriod(ToFloat(arg(0))); none(); }
        else if (aM == "setMode") { d.SetMode(str(0), str(1)); none(); }
        else if (aM == "getTrigSource") Put(S(d.GetTrigSource()));
        else if (aM == "getAction") Put(I(d.GetAction(static_cast<int>(ToInt(arg(0))), static_cast<int>(ToInt(arg(1))), str(2) == "gate")));
        else if (aM == "updateLongPress") { d.UpdateLongPress(static_cast<int>(ToInt(arg(0)))); none(); }
        else if (aM == "getRawValues") {
            auto [s, p] = d.GetRawValues(str(0) == "gate", v.size() > 1 && arg(1).Truthy());
            Put(L({I(s), I(p)}));
        }
        else if (aM == "handle_button") { d.HandleButton(); none(); }
        else if (aM == "handle_gate") { d.HandleGate(); none(); }
        else if (aM == "handle_incremental_value") { d.HandleIncrementalValue(); none(); }
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "ep") {
        EncoderPages &p = *ob.ep;
        auto colour = [](const Colour &aC) { return L({I(aC[0]), I(aC[1]), I(aC[2])}); };
        if (aM == "step") { p.Step(ToFloat(arg(0))); none(); }
        else if (aM == "move") { p.Move(ToFloat(arg(0))); none(); }
        else if (aM == "nextPage") { p.NextPage(); none(); }
        else if (aM == "startChoosing") { p.StartChoosing(); none(); }
        else if (aM == "setCandidate") { p.SetCandidate(arg(0).Truthy()); none(); }
        else if (aM == "candidateShown") Put(B(p.CandidateShown()));
        else if (aM == "commitCandidate") Put(B(p.CommitCandidate()));
        else if (aM == "colour") Put(colour(p.PageColour(ToInt(arg(0)))));
        else if (aM == "marked") Put(B(p.Marked(ToInt(arg(0)))));
        else if (aM == "names") {
            std::vector<Value> n;
            for (auto &x : p.Names()) n.push_back(S(x));
            Put(L(n));
        }
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "set") {
        SettingManager &s = *ob.set;
        if (aM == "read") { s.Read(); none(); }
        else if (aM == "write") { s.Write(); none(); }
        else if (aM == "update") { s.Update(ToFloat(arg(0))); none(); }
        else if (aM == "getDefault") Put(s.GetDefault(str(0)));
        else if (aM == "load") Put(s.Load(str(0)));
        else if (aM == "hasSetting") Put(B(s.HasSetting(str(0))));
        else if (aM == "save") { s.Save(str(0), ToFloat(arg(1))); none(); }
        else if (aM == "getLastUpdate") Put(s.GetLastUpdate());
        else if (aM == "printSettings") none();
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "cfg") {
        ConfigSettings &c = *ob.cfg;
        if (aM == "load") { c.Load(); none(); }
        else if (aM == "applyAtStart") { c.ApplyAtStart(); none(); }
        else if (aM == "setPowerRegulator") Put(B(c.SetPowerRegulator(str(0))));
        else if (aM == "setNoPwm") { c.SetNoPwm(arg(0).Truthy()); none(); }
        else if (aM == "setLedStagger") { c.SetLedStagger(arg(0).Truthy()); none(); }
        else if (aM == "setServicesQuiet") { c.SetServicesQuiet(arg(0).Truthy()); none(); }
        else if (aM == "setWifiOn") { c.SetWifiOn(arg(0).Truthy()); none(); }
        else if (aM == "setWebServer") { c.SetWebServer(arg(0).Truthy()); none(); }
        else if (aM == "webServer") Put(B(c.WebServer()));
        else if (aM == "setLedDim") { c.SetLedDim(ToFloat(arg(0))); none(); }
        else if (aM == "setNebioFastGpio") { c.SetNebioFastGpio(arg(0).Truthy()); none(); }
        else if (aM == "setGateInterrupts") { c.SetGateInterrupts(arg(0).Truthy()); none(); }
        else if (aM == "setGateHoldoffMs") { c.SetGateHoldoffMs(ToFloat(arg(0))); none(); }
        else if (aM == "setButtonCombo") Put(B(c.SetButtonCombo(str(0))));
        else if (aM == "buttonCombo") Put(S(c.ButtonCombo()));
        else if (aM == "generation") Put(I(c.Generation()));
        else if (aM == "waitUntilApplied") { c.WaitUntilApplied(); none(); }
        else throw ScenarioError("AttributeError", aM);
    } else if (aPrefix == "h") {
        HandlerMethod(*ob.h, aM, v);
    } else if (aPrefix == "nc") {
        NebConfig &c = *ob.nc;
        if (aM == "encoderType") Put(S(c.EncoderType(str(0))));
        else if (aM == "outputPeriod") Put(F(Must(c.OutputPeriod())));
        else if (aM == "oscPort") Put(I(Must(c.OscPort())));
        else if (aM == "speedLeds") Put(c.SpeedLeds() ? S(*c.SpeedLeds()) : Value());
        else if (aM == "value") Put(c.Value(str(0)) ? S(*c.Value(str(0))) : Value());
        else if (aM == "routeNames") Put(Strs(c.RouteNames(str(0))));
        else if (aM == "scRoutes") Put(S(c.ScRoutes()));
        else throw ScenarioError("AttributeError", aM);
    } else {
        throw ScenarioError("ValueError", "unknown op " + aPrefix + "." + aM);
    }
}

void Runner::HandlerMethod(ControlHandler &aH, const std::string &aM, const std::vector<Value> &aV) {
    auto arg = [&](size_t aK) -> const Value & {
        if (aK >= aV.size()) throw ScenarioError("TypeError", "missing argument");
        return aV[aK];
    };
    auto str = [&](size_t aK) {
        if (arg(aK).mType != Value::Str) throw ScenarioError("TypeError", "not a str");
        return arg(aK).mS;
    };
    auto none = [&] { Put(Value()); };
    auto *e = dynamic_cast<EncoderControlHandler *>(&aH);
    auto *s = dynamic_cast<SCControlHandler *>(&aH);
    auto needE = [&]() -> EncoderControlHandler & {
        if (!e) throw ScenarioError("AttributeError", aM);
        return *e;
    };
    auto needS = [&]() -> SCControlHandler & {
        if (!s) throw ScenarioError("AttributeError", aM);
        return *s;
    };
    if (aM == "updateAll") { aH.UpdateAll(); none(); }
    else if (aM == "enterNormalMode") { aH.EnterNormalMode(); none(); }
    else if (aM == "enterSecondaryMode") { aH.EnterSecondaryMode(); none(); }
    else if (aM == "enterInstrSelMode") { aH.EnterInstrSelMode(); none(); }
    else if (aM == "saveInstrument") { aH.SaveInstrument(); none(); }
    else if (aM == "closeSockets") { aH.CloseSockets(); none(); }
    else if (aM == "setValue") { aH.SetValue(str(0), ToFloat(arg(1))); none(); }
    else if (aM == "setAltValue") { aH.SetAltValue(str(0), ToFloat(arg(1))); none(); }
    else if (aM == "getValue") Put(aH.GetValue(str(0)));
    else if (aM == "getAltValue") Put(aH.GetAltValue(str(0)));
    else if (aM == "getLEDValue") Put(aH.GetLedValue(str(0)));
    else if (aM == "getAltLEDValue") Put(aH.GetAltLedValue(str(0)));
    else if (aM == "getStaticVal") Put(aH.GetStaticVal(str(0)));
    else if (aM == "getAltStaticVal") Put(aH.GetAltStaticVal(str(0)));
    else if (aM == "getInstrValue") Put(aH.GetInstrValue(str(0)));
    else if (aM == "getInstrSelIdx") Put(I(aH.GetInstrSelIdx()));
    else if (aM == "setInstrSelOffset") { aH.SetInstrSelOffset(ToInt(arg(0))); none(); }
    else if (aM == "setInstrSelNumFiles") { aH.SetInstrSelNumFiles(ToInt(arg(0))); none(); }
    else if (aM == "setCurrentInstr") { aH.SetCurrentInstr(str(0)); none(); }
    else if (aM == "mode") Put(S(ModeName(aH.Mode())));
    else if (aM == "isRaw") Put(B(aH.IsRaw(str(0))));
    else if (aM == "inputClipCount") Put(I(aH.InputClipCount()));
    else if (aM == "restoreAltToDefault") { aH.RestoreAltToDefault(); none(); }
    else if (aM == "resistNormalSettings") { aH.ResistNormalSettings(); none(); }
    else if (aM == "resistSecondarySettings") { aH.ResistSecondarySettings(); none(); }
    else if (aM == "handleEndOfLoop") { aH.HandleEndOfLoop(); none(); }
    else if (aM == "handleRecordStatus") { aH.HandleRecordStatus(); none(); }
    else if (aM == "getEditFunctionFlag") Put(B(aH.GetEditFunctionFlag(str(0))));
    else if (aM == "clearEditFunctionFlag") { aH.ClearEditFunctionFlag(str(0)); none(); }
    else if (aM == "setEditFunctionFlag") { aH.SetEditFunctionFlag(str(0)); none(); }
    else if (aM == "updateChannel") { aH.UpdateChannel(str(0)); none(); }
    else if (aM == "updateAltChannel") { aH.UpdateAltChannel(str(0)); none(); }
    else if (aM == "setInputLevel") { aH.SetInputLevel(ToFloat(arg(0))); none(); }
    else if (aM == "comboHeld") Put(B(aH.ComboHeld()));
    else if (aM == "comboLayer") Put(I(aH.ComboLayer()));
    else if (aM == "writeBufferToAudioFile") { aH.WriteBufferToAudioFile(); none(); }
    else if (aM == "printAllControls") { aH.PrintAllControls(); none(); }
    else if (aM == "printAllControlsVerbose") { aH.PrintAllControlsVerbose(); none(); }
    else if (aM == "getEndOfLoopState") Put(B(aH.GetEndOfLoopState()));
    // controlhandlerEncoders
    else if (aM == "pageStep") { needE().PageStep(str(0), ToFloat(arg(1))); none(); }
    else if (aM == "pageJump") { needE().PageJump(str(0), ToFloat(arg(1))); none(); }
    else if (aM == "nextPage") { needE().NextPage(str(0)); none(); }
    else if (aM == "setCvOn") { needE().SetCvOn(str(0), arg(1).Truthy()); none(); }
    else if (aM == "cvAssignActive") Put(B(needE().CvAssignActive()));
    else if (aM == "sendPages") { needE().SendPages(aV.empty() ? false : arg(0).Truthy()); none(); }
    else if (aM == "savePages") { needE().SavePages(); none(); }
    else if (aM == "sendsControl") Put(B(needE().SendsControl(str(0))));
    else if (aM == "encoderCV") Put(needE().EncoderCv(str(0)));
    else if (aM == "updateHoldLayer") { needE().UpdateHoldLayer(); none(); }
    else if (aM == "updateCvAssign") { needE().UpdateCvAssign(); none(); }
    else if (aM == "sendPath") { needE().SendPath(str(0), arg(1).Number()); none(); }
    else if (aM == "routePath") { needE().RoutePath(str(0), arg(1).Number()); none(); }
    else if (aM == "sendControl") { needE().SendControl(str(0), ToFloat(arg(1))); none(); }
    else if (aM == "playbackSpeed") {
        auto speed = needE().PlaybackSpeed();
        Put(speed ? F(*speed) : Value());
    }
    else if (aM == "startRawEncoders") { needE().StartRawEncoders(); none(); }
    else if (aM == "setRawActive") { needE().SetRawActive(arg(0).Truthy()); none(); }
    // controlhandlerSC
    else if (aM == "synthIsUpStatus") { needS().SynthIsUpStatus(); none(); }
    else if (aM == "waitForSclangPort") Put(B(aV.empty() ? needS().WaitForSclangPort() : needS().WaitForSclangPort(arg(0).Number())));
    else if (aM == "loadScSynth") { needS().LoadScSynth(PyStr(arg(0))); none(); }
    else if (aM == "closeScSynthProcess") { needS().CloseScSynthProcess(); none(); }
    else if (aM == "sendAll") { needE().SendAll(); none(); }
    else throw ScenarioError("AttributeError", aM);
}

}  // namespace

// runner <scenario> [--expect <trace>]: prints the trace, or with --expect
// compares it with the expected one (CTest) and exits 1 on a difference.
int main(int argc, char **argv) {
    if (argc != 2 && !(argc == 4 && std::string(argv[2]) == "--expect")) {
        std::fprintf(stderr, "usage: runner <scenario> [--expect <trace>]\n");
        return 2;
    }
    Logger::SetRootLevel(CRITICAL);
    // The scenarios call Nebulae's parts with impossible values on purpose: a
    // failed NEB_ASSERT is the error they expect, not a stop.
    gAssertHook = [](const std::string &aWhat) { throw ScenarioError("AssertionError", aWhat); };
    // A git checkout with core.autocrlf gives CRLF lines.
    auto readLine = [](std::istream &aIn, std::string &aLine) {
        if (!std::getline(aIn, aLine)) return false;
        if (!aLine.empty() && aLine.back() == '\r') aLine.pop_back();
        return true;
    };
    std::ifstream f(argv[1]);
    gRepo = std::filesystem::absolute(argv[1]).parent_path().parent_path().parent_path().parent_path().parent_path();
    std::vector<std::string> lines;
    std::string l;
    while (readLine(f, l)) lines.push_back(l);
    char tmpl[] = "/tmp/nebport_cpp_XXXXXX";
    std::string dir = ::mkdtemp(tmpl);
    SetNebioC(&gClib);
    SetClock(&gFakeClock);
    SetRandom(&gFakeRandom);
    std::vector<std::string> out;
    {
        Runner r(dir);
        out = r.Run(lines);
    }
    ::chdir("/");
    std::system(("rm -rf '" + dir + "'").c_str());
    if (argc == 4) {
        std::ifstream e(argv[3]);
        std::vector<std::string> want;
        while (readLine(e, l)) want.push_back(l);
        for (size_t k = 0; k < std::max(want.size(), out.size()); ++k) {
            std::string w = k < want.size() ? want[k] : "<end>", g = k < out.size() ? out[k] : "<end>";
            if (w != g) {
                std::printf("trace line %zu differs\n  expected: %s\n  got:      %s\n", k + 1, w.c_str(), g.c_str());
                return 1;
            }
        }
        std::printf("%zu trace lines as expected\n", out.size());
        return 0;
    }
    for (auto &x : out) std::cout << x << "\n";
    return 0;
}
