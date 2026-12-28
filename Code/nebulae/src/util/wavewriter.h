// The record buffer as a stereo 48 kHz WAV (32-bit float, or 16-bit with
// buffer_16bit) on the USB
// stick (neb_buffer_<n>.wav), n counted in buffer_cnt.txt.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "util/classlogger.h"
#include "util/textnum.h"

namespace neb {

// fileloader.FileLoader as WaveWriter uses it.
class UsbStick {
public:
    virtual ~UsbStick() = default;
    virtual void Mount() = 0;
    virtual void Umount() = 0;
    virtual bool IsUsbMounted() = 0;
};

struct DiskSpace {
    unsigned long long fBsize = 0, fBfree = 0;
};

class WaveWriter {
public:
    WaveWriter(UsbStick &aUsb, std::string aFpath = "/home/alarm/QB_Nebulae_V2/Code/config/buffer_cnt.txt",
               std::string aOutpath = "/mnt/memory/");
    bool WriteStereoWaveFile(const std::vector<double> &aDatal, const std::vector<double> &aDatar,
                             double aLength);

    std::string mFpath, mOutpath;
    long long mNumWritten = 0;  // buffer_cnt.txt: the next buffer's number
    std::string mDefaultName = "neb_buffer_", mExtension = ".wav";
    // false: 32-bit float samples as Csound has them (lossless, peaks above
    // 0 dBFS kept); true: 16 bits, rounded and clipped to the range.
    bool mPcm16 = false;
    int mNchannels = 2, mFramerate = 48000;
    // The stick's free space (/mnt/memory); nullopt when it cannot be read.
    std::function<std::optional<DiskSpace>(const std::string &)> mStatvfs;

private:
    bool WriteCount();  // false (logged) when it cannot be written
    UsbStick &mUsb;
    Logger mLog{"WaveWriter"};
};

}  // namespace neb
