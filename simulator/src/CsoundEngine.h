// Csound for the Csound bank, as nebulae.py drives it through ctcsound: the
// Csound 6 library loaded at run time (no headers or import library at build
// time), performing on a thread of its own.
#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "nebio_api.h"

namespace sim {

class CsoundEngine : public neb::Csound, private juce::Thread {
public:
    using Log = std::function<void(const juce::String &)>;

    explicit CsoundEngine(Log log);
    ~CsoundEngine() override;

    // The library at path; false (and a log line) when it or a function is missing.
    bool load(const juce::File &library);
    // Compiles and starts the performance; false on a Csound error.
    bool start(const std::vector<std::string> &options, const std::string &orc, const std::string &sco);
    void stop();
    bool performing() const { return isThreadRunning(); }

    double *channelPtr(const std::string &name, int flags) override;
    void setControlChannel(const std::string &name, const neb::Value &value) override;
    std::vector<double> table(int number) override;

private:
    void run() override;
    void pumpMessages();

    template <typename F>
    bool bind(F &fn, const char *name);

    Log log_;
    juce::DynamicLibrary library_;
    juce::String loaded_;
    void *csound_ = nullptr;

    int (*initialize_)(int) = nullptr;
    void *(*create_)(void *) = nullptr;
    void (*destroy_)(void *) = nullptr;
    int (*setOption_)(void *, const char *) = nullptr;
    int (*compileOrc_)(void *, const char *) = nullptr;
    int (*readScore_)(void *, const char *) = nullptr;
    int (*start_)(void *) = nullptr;
    int (*performKsmps_)(void *) = nullptr;
    void (*stopPerf_)(void *) = nullptr;
    int (*cleanup_)(void *) = nullptr;
    int (*getChannelPtr_)(void *, double **, const char *, int) = nullptr;
    void (*setControlChannel_)(void *, const char *, double) = nullptr;
    int (*getTable_)(void *, double **, int) = nullptr;
    void (*createMessageBuffer_)(void *, int) = nullptr;
    const char *(*getFirstMessage_)(void *) = nullptr;
    void (*popFirstMessage_)(void *) = nullptr;
    int (*getMessageCnt_)(void *) = nullptr;
};

}  // namespace sim
