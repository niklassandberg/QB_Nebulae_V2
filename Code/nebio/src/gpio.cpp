#include "gpio.h"

#include <cstdlib>

#include "log.h"

namespace nebio {

GpioChip &GpioChip::Instance() {
    // Never destroyed: threads may still use it while the process exits.
    static GpioChip *sChip = new GpioChip();
    return *sChip;
}

GpioChip::~GpioChip() {
    if (mChip) gpiod_chip_close(mChip);
}

gpiod_chip *GpioChip::Get() {
    std::lock_guard<std::mutex> lock(mMutex);
    if (mChip) return mChip;
    const char *path = std::getenv("NEBIO_GPIOCHIP");
    if (!path) path = "/dev/gpiochip0";
    mChip = gpiod_chip_open(path);
    if (!mChip) LogError("could not open %s", path);
    return mChip;
}

GpioLines::~GpioLines() { Release(); }

void GpioLines::Release() {
    if (mEvents) {
        gpiod_edge_event_buffer_free(mEvents);
        mEvents = nullptr;
    }
    if (mReq) {
        gpiod_line_request_release(mReq);
        mReq = nullptr;
    }
    mPins.clear();
}

bool GpioLines::Request(const std::vector<unsigned> &aPins, gpiod_line_settings *aSettings) {
    gpiod_chip *chip = GpioChip::Instance().Get();
    if (!chip || !aSettings) return false;

    gpiod_line_config *lineCfg = gpiod_line_config_new();
    gpiod_request_config *reqCfg = gpiod_request_config_new();
    bool ok = false;
    if (lineCfg && reqCfg &&
        gpiod_line_config_add_line_settings(lineCfg, aPins.data(), aPins.size(), aSettings) == 0) {
        gpiod_request_config_set_consumer(reqCfg, "nebio");
        mReq = gpiod_chip_request_lines(chip, reqCfg, lineCfg);
        ok = mReq != nullptr;
    }
    if (ok) {
        mPins = aPins;
    } else {
        LogError("could not request %zu GPIO line(s) starting at %u", aPins.size(),
                 aPins.empty() ? 0u : aPins[0]);
    }
    if (reqCfg) gpiod_request_config_free(reqCfg);
    if (lineCfg) gpiod_line_config_free(lineCfg);
    return ok;
}

gpiod_line_settings *GpioLines::InputSettings(Bias aBias, bool aEdgeEvents) const {
    gpiod_line_settings *s = gpiod_line_settings_new();
    if (!s) return nullptr;
    gpiod_line_settings_set_direction(s, GPIOD_LINE_DIRECTION_INPUT);
    gpiod_line_settings_set_bias(s, aBias == Bias::PullUp ? GPIOD_LINE_BIAS_PULL_UP
                                                         : GPIOD_LINE_BIAS_DISABLED);
    gpiod_line_settings_set_edge_detection(s, aEdgeEvents ? GPIOD_LINE_EDGE_BOTH : GPIOD_LINE_EDGE_NONE);
    return s;
}

bool GpioLines::RequestInputs(const std::vector<unsigned> &aPins, Bias aBias, bool aEdgeEvents) {
    Release();
    mBias = aBias;
    gpiod_line_settings *s = InputSettings(aBias, aEdgeEvents);
    if (!s) return false;
    bool ok = Request(aPins, s);
    gpiod_line_settings_free(s);
    if (ok && aEdgeEvents) {
        mEvents = gpiod_edge_event_buffer_new(64);
        if (!mEvents) {
            Release();
            return false;
        }
    }
    return ok;
}

bool GpioLines::RequestOutputs(const std::vector<unsigned> &aPins, int aInitialValue) {
    Release();
    gpiod_line_settings *s = gpiod_line_settings_new();
    if (!s) return false;
    gpiod_line_settings_set_direction(s, GPIOD_LINE_DIRECTION_OUTPUT);
    gpiod_line_settings_set_output_value(
        s, aInitialValue ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
    bool ok = Request(aPins, s);
    gpiod_line_settings_free(s);
    return ok;
}

bool GpioLines::SetEdgeDetection(bool aOn) {
    if (!mReq || !mEvents) return false;
    gpiod_line_settings *s = InputSettings(mBias, aOn);
    gpiod_line_config *lineCfg = gpiod_line_config_new();
    bool ok = s && lineCfg &&
              gpiod_line_config_add_line_settings(lineCfg, mPins.data(), mPins.size(), s) == 0 &&
              gpiod_line_request_reconfigure_lines(mReq, lineCfg) == 0;
    if (!ok) LogError("could not switch edge detection %s", aOn ? "on" : "off");
    if (lineCfg) gpiod_line_config_free(lineCfg);
    if (s) gpiod_line_settings_free(s);
    return ok;
}

int GpioLines::Get(unsigned aPin) const {
    if (!mReq) return -1;
    gpiod_line_value v = gpiod_line_request_get_value(mReq, aPin);
    if (v == GPIOD_LINE_VALUE_ERROR) return -1;
    return v == GPIOD_LINE_VALUE_ACTIVE ? 1 : 0;
}

bool GpioLines::GetAll(std::vector<int> &aValues) {
    if (!mReq) return false;
    std::vector<gpiod_line_value> raw(mPins.size());
    if (gpiod_line_request_get_values(mReq, raw.data()) != 0) return false;
    aValues.resize(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) aValues[i] = raw[i] == GPIOD_LINE_VALUE_ACTIVE ? 1 : 0;
    return true;
}

void GpioLines::Set(unsigned aPin, int aValue) {
    if (!mReq) return;
    gpiod_line_request_set_value(mReq, aPin,
                                 aValue ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
}

int GpioLines::WaitEdges(int64_t aTimeoutNs, std::vector<Edge> &aOut) {
    aOut.clear();
    if (!mReq || !mEvents) return -1;
    int r = gpiod_line_request_wait_edge_events(mReq, aTimeoutNs);
    if (r <= 0) return r;
    int n = gpiod_line_request_read_edge_events(mReq, mEvents, 64);
    if (n < 0) return -1;
    for (int i = 0; i < n; ++i) {
        gpiod_edge_event *ev = gpiod_edge_event_buffer_get_event(mEvents, i);
        Edge e;
        e.pin = gpiod_edge_event_get_line_offset(ev);
        e.level = gpiod_edge_event_get_event_type(ev) == GPIOD_EDGE_EVENT_RISING_EDGE ? 1 : 0;
        aOut.push_back(e);
    }
    return n;
}

}  // namespace nebio
