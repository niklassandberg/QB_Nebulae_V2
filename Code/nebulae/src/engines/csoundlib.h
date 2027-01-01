// Csound for the Csound bank, through the Csound API: the
// Csound 6 library loaded at run time (no headers or import library at build
// time), performing on a thread of its own (CsoundPerformanceThread).
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "host/nebio_api.h"

namespace neb {

class CsoundLib : public Csound {
public:
    using Log = std::function<void(const std::string &)>;

    explicit CsoundLib(Log aLog);
    ~CsoundLib() override;

    // The library at path; false (and a log line) when it or a function is missing.
    bool Load(const std::string &aLibrary);
    // Compiles and starts the performance; false on a Csound error.
    bool Start(const std::vector<std::string> &aOptions, const std::string &aOrc, const std::string &aSco);
    void Stop();
    bool Performing() const { return mPerforming; }
    // The instance stays, silent and empty: every instance of aInstruments
    // off, every table freed except aKept tables from aFirstKept on. False:
    // nothing performs.
    bool SoftReset(const std::vector<std::string> &aInstruments, int aFirstKept, int aKept);
    // An orchestra and score into the performing instance; false on a Csound error.
    bool Compile(const std::string &aOrc, const std::string &aSco);
    // The orchestra's NebReady has run (Conductor): instr 1's init is done.
    bool Ready();
    // Runs first on the performance thread: the Pi gives it real-time priority.
    std::function<void()> mOnPerformanceThread;

    double *ChannelPtr(const std::string &aName, int aFlags) override;
    void SetControlChannel(const std::string &aName, double aValue) override;
    std::vector<double> Table(int aNumber) override;

private:
    void Perform();
    void PumpMessages();

    template <typename F>
    bool Bind(F &aFn, const char *aName);

    Log mLog;
    void *mLibrary = nullptr;
    std::string mLoaded;
    void *mCsound = nullptr;
    std::thread mThread;
    std::atomic<bool> mStop{false}, mPerforming{false};
    // Csound's API is not thread safe: a compile or kill while it performs
    // waits for the end of the k-cycle. The performance thread (real time)
    // steps aside while mWaiting > 0, else it would take mApi straight back.
    struct ApiLock {
        explicit ApiLock(CsoundLib &aLib);
        ~ApiLock();
        CsoundLib &mLib;
        std::unique_lock<std::mutex> mLock;
    };
    std::mutex mApi;
    std::condition_variable mApiFree;
    std::atomic<int> mWaiting{0};
    bool mFreeDefined = false;

    int (*mInitialize)(int) = nullptr;
    void *(*mCreate)(void *) = nullptr;
    void (*mDestroy)(void *) = nullptr;
    int (*mSetOption)(void *, const char *) = nullptr;
    int (*mCompileOrc)(void *, const char *) = nullptr;
    int (*mReadScore)(void *, const char *) = nullptr;
    int (*mStart)(void *) = nullptr;
    int (*mPerformKsmps)(void *) = nullptr;
    int (*mCleanup)(void *) = nullptr;
    int (*mGetChannelPtr)(void *, double **, const char *, int) = nullptr;
    void (*mSetControlChannel)(void *, const char *, double) = nullptr;
    int (*mGetTable)(void *, double **, int) = nullptr;
    void (*mCreateMessageBuffer)(void *, int) = nullptr;
    const char *(*mGetFirstMessage)(void *) = nullptr;
    void (*mPopFirstMessage)(void *) = nullptr;
    int (*mGetMessageCnt)(void *) = nullptr;
    int (*mKillInstance)(void *, double, char *, int, int) = nullptr;
    void (*mInputMessage)(void *, const char *) = nullptr;
    double (*mGetControlChannel)(void *, const char *, int *) = nullptr;
};

}  // namespace neb
