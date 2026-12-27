// ALSA control "Input Clip Count" of the patched card driver
// (Resources/kernel/0003-rpi-proto-input-clip-count.patch).
#pragma once

#include <chrono>
#include <mutex>

namespace nebio {

class CardClip {
public:
    static CardClip &Instance();

    // See nebio_card_clip_count.
    int Count();

private:
    CardClip() = default;
    bool Open();
    void Close();

    std::mutex mMutex;
    void *mCtl = nullptr;    // snd_ctl_t
    void *mValue = nullptr;  // snd_ctl_elem_value_t
    std::chrono::steady_clock::time_point mNextOpen{};
    bool mReported = false;  // found / not found is logged once
};

}  // namespace nebio
