// gpio.h - thin RAII wrapper around libgpiod v2 line requests.
#pragma once

#include <gpiod.h>

#include <cstdint>
#include <mutex>
#include <vector>

namespace nebio {

// One open /dev/gpiochipN, shared by inputs and LEDs.
class GpioChip {
public:
    static GpioChip &Instance();
    gpiod_chip *Get();  // opens lazily, nullptr on failure

private:
    GpioChip() = default;
    ~GpioChip();
    std::mutex mMutex;
    gpiod_chip *mChip = nullptr;
};

enum class Bias { Off, PullUp };  // Off = pull disabled, like RPi.GPIO PUD_OFF

// A set of lines requested together with the same settings.
class GpioLines {
public:
    GpioLines() = default;
    ~GpioLines();
    GpioLines(const GpioLines &) = delete;
    GpioLines &operator=(const GpioLines &) = delete;

    bool RequestInputs(const std::vector<unsigned> &aPins, Bias aBias, bool aEdgeEvents);
    bool RequestOutputs(const std::vector<unsigned> &aPins, int aInitialValue);
    void Release();
    // Inputs only: edge detection on/off on the same request. Off frees the
    // kernel interrupts; the levels can still be read.
    bool SetEdgeDetection(bool aOn);

    bool Ok() const { return mReq != nullptr; }
    int Get(unsigned aPin) const;            // 0/1, -1 on error
    bool GetAll(std::vector<int> &aValues);  // in request order
    void Set(unsigned aPin, int aValue);

    // Edge events (only for RequestInputs(..., aEdgeEvents=true)).
    // Waits up to aTimeoutNs; returns number of events read, 0 on timeout, -1 on error.
    struct Edge {
        unsigned pin;
        int level;
    };
    int WaitEdges(int64_t aTimeoutNs, std::vector<Edge> &aOut);

    const std::vector<unsigned> &Pins() const { return mPins; }

private:
    bool Request(const std::vector<unsigned> &aPins, gpiod_line_settings *aSettings);
    gpiod_line_settings *InputSettings(Bias aBias, bool aEdgeEvents) const;
    gpiod_line_request *mReq = nullptr;
    Bias mBias = Bias::Off;
    gpiod_edge_event_buffer *mEvents = nullptr;
    std::vector<unsigned> mPins;
};

}  // namespace nebio
