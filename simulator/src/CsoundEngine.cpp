#include "CsoundEngine.h"

#if JUCE_WINDOWS
#include <windows.h>
#endif

namespace sim {

namespace {
// csound.h: CSOUNDINIT_NO_SIGNAL_HANDLER | CSOUNDINIT_NO_ATEXIT
constexpr int kInitFlags = 1 | 2;
}  // namespace

CsoundEngine::CsoundEngine(Log log) : juce::Thread("Csound"), log_(std::move(log)) {}

CsoundEngine::~CsoundEngine() { stop(); }

template <typename F>
bool CsoundEngine::bind(F &fn, const char *name) {
    fn = reinterpret_cast<F>(library_.getFunction(name));
    if (!fn) log_(juce::String("Csound: no ") + name + " in " + loaded_);
    return fn != nullptr;
}

bool CsoundEngine::load(const juce::File &library) {
    if (loaded_ == library.getFullPathName()) return true;
    stop();
    library_.close();
    loaded_ = library.getFullPathName();
#if JUCE_WINDOWS
    // Csound's own DLLs (libsndfile, portaudio, the opcode plugins) are next to it.
    SetDllDirectoryA(library.getParentDirectory().getFullPathName().toRawUTF8());
#endif
    if (!library_.open(loaded_)) {
        log_("Csound: cannot load " + loaded_);
        loaded_.clear();
        return false;
    }
    bool ok = bind(initialize_, "csoundInitialize") && bind(create_, "csoundCreate") &&
              bind(destroy_, "csoundDestroy") && bind(setOption_, "csoundSetOption") &&
              bind(compileOrc_, "csoundCompileOrc") && bind(readScore_, "csoundReadScore") &&
              bind(start_, "csoundStart") && bind(performKsmps_, "csoundPerformKsmps") &&
              bind(stopPerf_, "csoundStop") && bind(cleanup_, "csoundCleanup") &&
              bind(getChannelPtr_, "csoundGetChannelPtr") && bind(setControlChannel_, "csoundSetControlChannel") &&
              bind(getTable_, "csoundGetTable") && bind(createMessageBuffer_, "csoundCreateMessageBuffer") &&
              bind(getFirstMessage_, "csoundGetFirstMessage") && bind(popFirstMessage_, "csoundPopFirstMessage") &&
              bind(getMessageCnt_, "csoundGetMessageCnt");
    if (!ok) {
        library_.close();
        loaded_.clear();
        return false;
    }
    initialize_(kInitFlags);
    return true;
}

bool CsoundEngine::start(const std::vector<std::string> &options, const std::string &orc, const std::string &sco) {
    stop();
    csound_ = create_(nullptr);
    if (!csound_) return false;
    createMessageBuffer_(csound_, 0);
    for (auto &o : options) setOption_(csound_, o.c_str());
    bool ok = compileOrc_(csound_, orc.c_str()) == 0 && readScore_(csound_, sco.c_str()) == 0 && start_(csound_) == 0;
    pumpMessages();
    if (!ok) {
        log_("Csound: the orchestra did not start");
        destroy_(csound_);
        csound_ = nullptr;
        return false;
    }
    startThread(juce::Thread::Priority::highest);
    return true;
}

void CsoundEngine::stop() {
    if (!csound_) return;
    signalThreadShouldExit();
    stopThread(4000);
    cleanup_(csound_);
    pumpMessages();
    destroy_(csound_);
    csound_ = nullptr;
}

void CsoundEngine::run() {
    int n = 0;
    while (!threadShouldExit() && performKsmps_(csound_) == 0)
        if (++n % 64 == 0) pumpMessages();
    pumpMessages();
}

void CsoundEngine::pumpMessages() {
    if (!csound_) return;
    while (getMessageCnt_(csound_) > 0) {
        juce::String line(getFirstMessage_(csound_));
        popFirstMessage_(csound_);
        line = line.trimEnd();
        if (line.isNotEmpty()) log_("csound: " + line);
    }
}

double *CsoundEngine::channelPtr(const std::string &name, int flags) {
    double *p = nullptr;
    if (!csound_ || getChannelPtr_(csound_, &p, name.c_str(), flags) != 0) return nullptr;
    return p;
}

void CsoundEngine::setControlChannel(const std::string &name, const neb::Value &value) {
    if (csound_) setControlChannel_(csound_, name.c_str(), value.number());
}

std::vector<double> CsoundEngine::table(int number) {
    double *t = nullptr;
    int n = csound_ ? getTable_(csound_, &t, number) : -1;
    if (n <= 0 || !t) return {};
    return std::vector<double>(t, t + n);
}

}  // namespace sim
