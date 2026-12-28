#include "engines/csoundlib.h"

#include "host/posix_compat.h"

namespace neb {

namespace {
// csound.h: CSOUNDINIT_NO_SIGNAL_HANDLER | CSOUNDINIT_NO_ATEXIT. Csound's own
// handlers ignore SIGTERM: systemd would wait 90 s for SIGKILL.
constexpr int kInitFlags = 1 | 2;

std::string TrimEnd(std::string aS) {
    while (!aS.empty() && (aS.back() == '\n' || aS.back() == '\r' || aS.back() == ' ')) aS.pop_back();
    return aS;
}
}  // namespace

CsoundLib::CsoundLib(Log aLog) : mLog(std::move(aLog)) {}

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
              Bind(mGetMessageCnt, "csoundGetMessageCnt");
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
    mThread = std::thread([this] { Perform(); });
    return true;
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
    while (!mStop && mPerformKsmps(mCsound) == 0)
        if (++n % 64 == 0) PumpMessages();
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
