#include "engines/csoundlib.h"

#include <chrono>

#include "host/posix_compat.h"
#include "util/textnum.h"

namespace neb {

namespace {
// csound.h: CSOUNDINIT_NO_SIGNAL_HANDLER | CSOUNDINIT_NO_ATEXIT. Csound's own
// handlers ignore SIGTERM: systemd would wait 90 s for SIGKILL.
constexpr int kInitFlags = 1 | 2;
// SoftReset looks for tables below this number.
constexpr int kMaxTable = 2000;

std::string TrimEnd(std::string aS) {
    while (!aS.empty() && (aS.back() == '\n' || aS.back() == '\r' || aS.back() == ' ')) aS.pop_back();
    return aS;
}
}  // namespace

CsoundLib::CsoundLib(Log aLog) : mLog(std::move(aLog)) {}

CsoundLib::ApiLock::ApiLock(CsoundLib &aLib) : mLib(aLib) {
    ++mLib.mWaiting;
    mLock = std::unique_lock<std::mutex>(mLib.mApi);
}

CsoundLib::ApiLock::~ApiLock() {
    mLock.unlock();
    if (--mLib.mWaiting == 0) mLib.mApiFree.notify_all();
}

CsoundLib::~CsoundLib() {
    Stop();
    if (mLibrary) CloseLibrary(mLibrary);
}

template <typename F>
bool CsoundLib::Bind(F &aFn, const char *aName) {
    aFn = reinterpret_cast<F>(LibrarySymbol(mLibrary, aName));
    if (!aFn) mLog(std::string("Csound: no ") + aName + " in " + mLoaded);
    return aFn != nullptr;
}

bool CsoundLib::Load(const std::string &aLibrary) {
    if (mLoaded == aLibrary && mLibrary) return true;
    Stop();
    if (mLibrary) CloseLibrary(mLibrary);
    mLoaded = aLibrary;
    mLibrary = OpenLibrary(aLibrary.c_str());
    if (!mLibrary) {
        mLog("Csound: cannot load " + aLibrary);
        mLoaded.clear();
        return false;
    }
    bool ok = Bind(mInitialize, "csoundInitialize") && Bind(mCreate, "csoundCreate") &&
              Bind(mDestroy, "csoundDestroy") && Bind(mSetOption, "csoundSetOption") &&
              Bind(mCompileOrc, "csoundCompileOrc") && Bind(mReadScore, "csoundReadScore") &&
              Bind(mStart, "csoundStart") && Bind(mPerformKsmps, "csoundPerformKsmps") &&
              Bind(mCleanup, "csoundCleanup") && Bind(mGetChannelPtr, "csoundGetChannelPtr") &&
              Bind(mSetControlChannel, "csoundSetControlChannel") && Bind(mGetTable, "csoundGetTable") &&
              Bind(mCreateMessageBuffer, "csoundCreateMessageBuffer") &&
              Bind(mGetFirstMessage, "csoundGetFirstMessage") && Bind(mPopFirstMessage, "csoundPopFirstMessage") &&
              Bind(mGetMessageCnt, "csoundGetMessageCnt") && Bind(mKillInstance, "csoundKillInstance") &&
              Bind(mInputMessage, "csoundInputMessage") &&
              Bind(mGetControlChannel, "csoundGetControlChannel");
    if (!ok) {
        CloseLibrary(mLibrary);
        mLibrary = nullptr;
        mLoaded.clear();
        return false;
    }
    mInitialize(kInitFlags);
    return true;
}

bool CsoundLib::Start(const std::vector<std::string> &aOptions, const std::string &aOrc, const std::string &aSco) {
    Stop();
    if (!mLibrary) return false;
    mCsound = mCreate(nullptr);
    if (!mCsound) return false;
    mCreateMessageBuffer(mCsound, 0);
    for (auto &o : aOptions) mSetOption(mCsound, o.c_str());
    bool ok = mCompileOrc(mCsound, aOrc.c_str()) == 0 && mReadScore(mCsound, aSco.c_str()) == 0 && mStart(mCsound) == 0;
    PumpMessages();
    if (!ok) {
        mLog("Csound: the orchestra did not start");
        mDestroy(mCsound);
        mCsound = nullptr;
        return false;
    }
    mStop = false;
    mPerforming = true;
    mFreeDefined = false;
    mThread = std::thread([this] { Perform(); });
    return true;
}

bool CsoundLib::SoftReset(const std::vector<std::string> &aInstruments, int aFirstKept, int aKept) {
    if (!mCsound || !mPerforming) return false;
    // Twice: an event scheduled in the k-cycle of the first pass starts after it.
    for (int pass = 0; pass < 2; ++pass) {
        {
            ApiLock lock(*this);
            for (auto &id : aInstruments) {
                auto number = ParseInt(id);
                if (number)
                    mKillInstance(mCsound, static_cast<double>(*number), nullptr, 0, 0);
                else
                    mKillInstance(mCsound, 0, const_cast<char *>(id.c_str()), 0, 0);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::string tables;
    {
        ApiLock lock(*this);
        for (int t = 1; t < kMaxTable; ++t) {
            if (t >= aFirstKept && t < aFirstKept + aKept) continue;
            double *p = nullptr;
            if (mGetTable(mCsound, &p, t) > 0) tables += " " + std::to_string(t);
        }
        if (!tables.empty()) {
            // Csound 6.18's ftfree keeps a table's data (csoundFTDelete frees
            // only its header); a table given a new size frees it: shrunk first.
            if (!mFreeDefined)
                mCompileOrc(mCsound,
                            "instr NebFree\nindx = 4\nwhile indx <= pcount() do\nifn = p(indx)\n"
                            "itmp ftgen ifn, 0, 2, -2, 0, 0\nftfree ifn, 0\nindx += 1\nod\nturnoff\nendin\n");
            mFreeDefined = true;
            mInputMessage(mCsound, ("i \"NebFree\" 0 0.01" + tables).c_str());
        }
    }
    if (!tables.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    ApiLock lock(*this);
    PumpMessages();
    return true;
}

bool CsoundLib::Compile(const std::string &aOrc, const std::string &aSco) {
    if (!mCsound || !mPerforming) return false;
    ApiLock lock(*this);
    // The last instrument's NebReady set it.
    mSetControlChannel(mCsound, "neb_ready", 0);
    bool ok = mCompileOrc(mCsound, aOrc.c_str()) == 0 && mReadScore(mCsound, aSco.c_str()) == 0;
    PumpMessages();
    if (!ok) mLog("Csound: the orchestra did not compile into the running instance");
    return ok;
}

bool CsoundLib::Ready() {
    if (!mCsound) return false;
    int error = 0;
    return mGetControlChannel(mCsound, "neb_ready", &error) > 0 && error == 0;
}

void CsoundLib::Stop() {
    if (!mCsound) return;
    mStop = true;
    if (mThread.joinable()) mThread.join();
    mCleanup(mCsound);
    PumpMessages();
    mDestroy(mCsound);
    mCsound = nullptr;
}

void CsoundLib::Perform() {
    if (mOnPerformanceThread) mOnPerformanceThread();
    int n = 0;
    while (!mStop) {
        std::unique_lock<std::mutex> lock(mApi);
        mApiFree.wait(lock, [this] { return mWaiting.load() == 0; });
        if (mPerformKsmps(mCsound) != 0) break;
        if (++n % 64 == 0) PumpMessages();
    }
    PumpMessages();
    mPerforming = false;
}

void CsoundLib::PumpMessages() {
    if (!mCsound) return;
    while (mGetMessageCnt(mCsound) > 0) {
        std::string line = TrimEnd(mGetFirstMessage(mCsound));
        mPopFirstMessage(mCsound);
        if (!line.empty()) mLog("csound: " + line);
    }
}

double *CsoundLib::ChannelPtr(const std::string &aName, int aFlags) {
    double *p = nullptr;
    if (!mCsound || mGetChannelPtr(mCsound, &p, aName.c_str(), aFlags) != 0) return nullptr;
    return p;
}

void CsoundLib::SetControlChannel(const std::string &aName, double aValue) {
    if (mCsound) mSetControlChannel(mCsound, aName.c_str(), aValue);
}

std::vector<double> CsoundLib::Table(int aNumber) {
    double *t = nullptr;
    int n = mCsound ? mGetTable(mCsound, &t, aNumber) : -1;
    if (n <= 0 || !t) return {};
    return std::vector<double>(t, t + n);
}

}  // namespace neb
