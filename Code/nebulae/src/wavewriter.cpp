#include "wavewriter.h"

#include "fastmath.h"

#include <sys/stat.h>
#include "posix_compat.h"

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "settings.h"
#include "textfile.h"

namespace neb {

namespace {
void Le16(std::string &aOut, uint16_t aV) {
    aOut += static_cast<char>(aV & 0xff);
    aOut += static_cast<char>(aV >> 8);
}

void Le32(std::string &aOut, uint32_t aV) {
    for (int k = 0; k < 4; ++k) aOut += static_cast<char>((aV >> (8 * k)) & 0xff);
}
}  // namespace

WaveWriter::WaveWriter(UsbStick &aUsb, std::string aFpath, std::string aOutpath)
    : fpath(std::move(aFpath)), outpath(std::move(aOutpath)), mUsb(aUsb) {
    statvfs = [](const std::string &aPath) {
        struct statvfs st {};
        if (::statvfs(aPath.c_str(), &st) != 0) throw PyError(errno == ENOENT ? "FileNotFoundError" : "OSError", aPath);
        DiskSpace d;
        d.fBsize = st.f_bsize;
        d.fBfree = st.f_bfree;
        return d;
    };
    struct stat st;
    if (::stat(fpath.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
        for (const std::string &line : textfile::Lines(fpath)) {
            if (Strip(line).empty()) continue;
            auto n = ParseInt(line);
            if (!n) throw PyError("ValueError", "invalid literal for int()");
            numWritten = *n;
        }
    } else {
        numWritten = 0;
        WriteCount();
    }
}

void WaveWriter::WriteCount() {
    if (gRemountFs) std::system("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh rw");
    std::string err;
    if (!textfile::WriteAtomic(fpath, std::to_string(*numWritten), err)) throw PyError("FileNotFoundError", fpath);
    if (gRemountFs) std::system("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh ro");
}

bool WaveWriter::WriteStereoWaveFile(const std::vector<double> &aDatal, const std::vector<double> &aDatar,
                                     double aLengthValue) {
    bool success = false;
    // Csound's channel value is a float: a whole number of frames.
    auto length = static_cast<long long>(aLengthValue);
    mUsb.Mount();
    if (mUsb.IsUsbMounted()) {
        NLOG(mLog, INFO, "USB Mounted, proceeding");
        if (!numWritten) throw PyError("AttributeError", "'WaveWriter' object has no attribute 'num_written'");
        std::string filename = outpath + defaultName + std::to_string(*numWritten) + extension;
        const int sampwidth = pcm16 ? 2 : 4;
        if (length > 0) {
            DiskSpace disk = statvfs("/mnt/memory");
            unsigned long long bytesToWrite = static_cast<unsigned long long>(length) * nchannels * sampwidth;
            unsigned long long bytesAvailable = disk.fBsize * disk.fBfree;
            NLOG(mLog, INFO, "Calculated length: %lld", length);
            if (bytesToWrite < bytesAvailable) {
                // datal[idx:end] as numpy slices: never past the end.
                size_t nl = std::min<size_t>(aDatal.size(), length), nr = std::min<size_t>(aDatar.size(), length);
                std::FILE *out = nl == nr ? std::fopen(filename.c_str(), "wb") : nullptr;
                if (out) {
                    NLOG(mLog, INFO, "Writing Audio File. . . ");
                    uint32_t dataBytes = static_cast<uint32_t>(nl * nchannels * sampwidth);
                    std::string header;
                    header += "RIFF";
                    Le32(header, 36 + dataBytes);
                    header += "WAVEfmt ";
                    Le32(header, 16);
                    Le16(header, pcm16 ? 1 : 3);  // PCM, IEEE float
                    Le16(header, nchannels);
                    Le32(header, framerate);
                    Le32(header, framerate * nchannels * sampwidth);
                    Le16(header, nchannels * sampwidth);
                    Le16(header, sampwidth * 8);
                    if (!pcm16) {
                        // A float file has a fact chunk: its frames (some readers need it).
                        header += "fact";
                        Le32(header, 4);
                        Le32(header, static_cast<uint32_t>(nl));
                    }
                    header += "data";
                    Le32(header, dataBytes);
                    // RIFF's size: everything after its first 8 bytes.
                    uint32_t riff = static_cast<uint32_t>(header.size() - 8 + dataBytes);
                    for (int k = 0; k < 4; ++k) header[4 + k] = static_cast<char>((riff >> (8 * k)) & 0xff);
                    // The samples as they lie in memory: WAV is little-endian, like the Pi and the PC.
                    static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "WAV samples need a little-endian CPU");
                    bool ok = std::fwrite(header.data(), 1, header.size(), out) == header.size();
                    if (pcm16) {
                        std::vector<int16_t> frames(2 * nl);
                        for (size_t i = 0; i < nl; ++i) {
                            frames[2 * i] = SampleToInt16(aDatal[i]);
                            frames[2 * i + 1] = SampleToInt16(aDatar[i]);
                        }
                        ok = ok && std::fwrite(frames.data(), sizeof(int16_t), frames.size(), out) == frames.size();
                    } else {
                        std::vector<float> frames(2 * nl);
                        for (size_t i = 0; i < nl; ++i) {
                            frames[2 * i] = static_cast<float>(aDatal[i]);
                            frames[2 * i + 1] = static_cast<float>(aDatar[i]);
                        }
                        ok = ok && std::fwrite(frames.data(), sizeof(float), frames.size(), out) == frames.size();
                    }
                    ok = std::fclose(out) == 0 && ok;
                    if (ok) {
                        NLOG(mLog, INFO, "Done.");
                        *numWritten += 1;
                        try {
                            WriteCount();
                            success = true;
                        } catch (const PyError &) {
                            NLOG(mLog, ERROR, "Could not write file!");
                            std::remove(filename.c_str());
                        }
                    } else {
                        NLOG(mLog, ERROR, "Could not write file!");
                        std::remove(filename.c_str());
                    }
                } else {
                    // A half-written file is copied in from the stick at the
                    // next boot and Csound crashes on it.
                    NLOG(mLog, ERROR, "Could not write file!");
                    std::remove(filename.c_str());
                }
            } else {
                NLOG(mLog, WARNING, "Not enough room to write file.");
            }
        } else {
            NLOG(mLog, WARNING, "Buffer is empty. Nothing valuable to write.");
        }
    } else {
        NLOG(mLog, WARNING, "No USB Present -- not storing buffer");
    }
    mUsb.Umount();
    return success;
}

}  // namespace neb
