// Csound for the Csound bank, as nebulae.py drives it through ctcsound: the
// Csound 6 library loaded at run time (no headers or import library at build
// time), performing on a thread of its own (CsoundPerformanceThread).
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "nebio_api.h"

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
    // Runs first on the performance thread: the Pi gives it real-time priority.
    std::function<void()> onPerformanceThread;

    double *ChannelPtr(const std::string &aName, int aFlags) override;
    void SetControlChannel(const std::string &aName, double aValue) override;
    std::vector<double> table(int aNumber) override;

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
};

}  // namespace neb
