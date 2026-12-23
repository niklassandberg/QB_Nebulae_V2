#include "csoundlib.h"

#include "posix_compat.h"

namespace neb {

namespace {
// csound.h: CSOUNDINIT_NO_SIGNAL_HANDLER | CSOUNDINIT_NO_ATEXIT. Csound's own
// handlers ignore SIGTERM: systemd would wait 90 s for SIGKILL.
constexpr int kInitFlags = 1 | 2;

std::string trimEnd(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}
}  // namespace

CsoundLib::CsoundLib(Log log) : log_(std::move(log)) {}

CsoundLib::~CsoundLib() {
    stop();
    if (library_) closeLibrary(library_);
}

template <typename F>
bool CsoundLib::bind(F &fn, const char *name) {
    fn = reinterpret_cast<F>(librarySymbol(library_, name));
    if (!fn) log_(std::string("Csound: no ") + name + " in " + loaded_);
    return fn != nullptr;
}

bool CsoundLib::load(const std::string &library) {
    if (loaded_ == library && library_) return true;
    stop();
    if (library_) closeLibrary(library_);
    loaded_ = library;
    library_ = openLibrary(library.c_str());
    if (!library_) {
        log_("Csound: cannot load " + library);
        loaded_.clear();
        return false;
    }
    bool ok = bind(initialize_, "csoundInitialize") && bind(create_, "csoundCreate") &&
              bind(destroy_, "csoundDestroy") && bind(setOption_, "csoundSetOption") &&
              bind(compileOrc_, "csoundCompileOrc") && bind(readScore_, "csoundReadScore") &&
              bind(start_, "csoundStart") && bind(performKsmps_, "csoundPerformKsmps") &&
              bind(cleanup_, "csoundCleanup") && bind(getChannelPtr_, "csoundGetChannelPtr") &&
              bind(setControlChannel_, "csoundSetControlChannel") && bind(getTable_, "csoundGetTable") &&
              bind(createMessageBuffer_, "csoundCreateMessageBuffer") &&
              bind(getFirstMessage_, "csoundGetFirstMessage") && bind(popFirstMessage_, "csoundPopFirstMessage") &&
              bind(getMessageCnt_, "csoundGetMessageCnt");
    if (!ok) {
        closeLibrary(library_);
        library_ = nullptr;
        loaded_.clear();
        return false;
    }
    initialize_(kInitFlags);
    return true;
}

bool CsoundLib::start(const std::vector<std::string> &options, const std::string &orc, const std::string &sco) {
    stop();
    if (!library_) return false;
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
    stop_ = false;
    performing_ = true;
    thread_ = std::thread([this] { perform(); });
    return true;
}

void CsoundLib::stop() {
    if (!csound_) return;
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    cleanup_(csound_);
    pumpMessages();
    destroy_(csound_);
    csound_ = nullptr;
}

void CsoundLib::perform() {
    if (onPerformanceThread) onPerformanceThread();
    int n = 0;
    while (!stop_ && performKsmps_(csound_) == 0)
        if (++n % 64 == 0) pumpMessages();
    pumpMessages();
    performing_ = false;
}

void CsoundLib::pumpMessages() {
    if (!csound_) return;
    while (getMessageCnt_(csound_) > 0) {
        std::string line = trimEnd(getFirstMessage_(csound_));
        popFirstMessage_(csound_);
        if (!line.empty()) log_("csound: " + line);
    }
}

double *CsoundLib::channelPtr(const std::string &name, int flags) {
    double *p = nullptr;
    if (!csound_ || getChannelPtr_(csound_, &p, name.c_str(), flags) != 0) return nullptr;
    return p;
}

void CsoundLib::setControlChannel(const std::string &name, const Value &value) {
    if (csound_) setControlChannel_(csound_, name.c_str(), value.number());
}

std::vector<double> CsoundLib::table(int number) {
    double *t = nullptr;
    int n = csound_ ? getTable_(csound_, &t, number) : -1;
    if (n <= 0 || !t) return {};
    return std::vector<double>(t, t + n);
}

}  // namespace neb
