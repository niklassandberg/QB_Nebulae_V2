// wavewriter.py: the record buffer as a 16-bit stereo 48 kHz WAV on the USB
// stick (neb_buffer_<n>.wav), n counted in buffer_cnt.txt.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "classlogger.h"
#include "textnum.h"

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

    std::string fpath, outpath;
    std::optional<long long> numWritten;  // unset: buffer_cnt.txt had only blank lines
    std::string defaultName = "neb_buffer_", extension = ".wav";
    // false: 32-bit float samples as Csound has them (lossless, peaks above
    // 0 dBFS kept); true: 16 bits, rounded and clipped to the range.
    bool pcm16 = false;
    int nchannels = 2, framerate = 48000;
    std::function<DiskSpace(const std::string &)> statvfs;  // os.statvfs("/mnt/memory")

private:
    void WriteCount();
    UsbStick &mUsb;
    Logger mLog{"WaveWriter"};
};

}  // namespace neb
