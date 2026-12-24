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
void le16(std::string &out, uint16_t v) {
    out += static_cast<char>(v & 0xff);
    out += static_cast<char>(v >> 8);
}

void le32(std::string &out, uint32_t v) {
    for (int k = 0; k < 4; ++k) out += static_cast<char>((v >> (8 * k)) & 0xff);
}
}  // namespace

WaveWriter::WaveWriter(UsbStick &usb, std::string fpath_, std::string outpath_)
    : fpath(std::move(fpath_)), outpath(std::move(outpath_)), usb_(usb) {
    statvfs = [](const std::string &path) {
        struct statvfs st {};
        if (::statvfs(path.c_str(), &st) != 0) throw PyError(errno == ENOENT ? "FileNotFoundError" : "OSError", path);
        DiskSpace d;
        d.f_bsize = st.f_bsize;
        d.f_bfree = st.f_bfree;
        return d;
    };
    struct stat st;
    if (::stat(fpath.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
        for (const std::string &line : textfile::lines(fpath)) {
            if (strip(line).empty()) continue;
            auto n = pyInt(line);
            if (!n) throw PyError("ValueError", "invalid literal for int()");
            num_written = *n;
        }
    } else {
        num_written = 0;
        writeCount();
    }
}

void WaveWriter::writeCount() {
    if (remountFs) std::system("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh rw");
    std::ofstream f(fpath, std::ios::trunc);
    if (!f) throw PyError("FileNotFoundError", fpath);
    f << *num_written;
    f.close();
    if (remountFs) std::system("sh /home/alarm/QB_Nebulae_V2/Code/scripts/mountfs.sh ro");
}

bool WaveWriter::WriteStereoWaveFile(const std::vector<double> &datal, const std::vector<double> &datar,
                                     double lengthValue) {
    bool success = false;
    // Csound's channel value is a float: a whole number of frames.
    auto length = static_cast<long long>(lengthValue);
    usb_.mount();
    if (usb_.isUSBMounted()) {
        NLOG(log_, INFO, "USB Mounted, proceeding");
        if (!num_written) throw PyError("AttributeError", "'WaveWriter' object has no attribute 'num_written'");
        std::string filename = outpath + default_name + std::to_string(*num_written) + extension;
        const int sampwidth = pcm16 ? 2 : 4;
        if (length > 0) {
            DiskSpace disk = statvfs("/mnt/memory");
            unsigned long long bytesToWrite = static_cast<unsigned long long>(length) * nchannels * sampwidth;
            unsigned long long bytesAvailable = disk.f_bsize * disk.f_bfree;
            NLOG(log_, INFO, "Calculated length: %lld", length);
            if (bytesToWrite < bytesAvailable) {
                // datal[idx:end] as numpy slices: never past the end.
                size_t nl = std::min<size_t>(datal.size(), length), nr = std::min<size_t>(datar.size(), length);
                std::FILE *out = nl == nr ? std::fopen(filename.c_str(), "wb") : nullptr;
                if (out) {
                    NLOG(log_, INFO, "Writing Audio File. . . ");
                    uint32_t dataBytes = static_cast<uint32_t>(nl * nchannels * sampwidth);
                    std::string header;
                    header += "RIFF";
                    le32(header, 36 + dataBytes);
                    header += "WAVEfmt ";
                    le32(header, 16);
                    le16(header, pcm16 ? 1 : 3);  // PCM, IEEE float
                    le16(header, nchannels);
                    le32(header, framerate);
                    le32(header, framerate * nchannels * sampwidth);
                    le16(header, nchannels * sampwidth);
                    le16(header, sampwidth * 8);
                    if (!pcm16) {
                        // A float file has a fact chunk: its frames (some readers need it).
                        header += "fact";
                        le32(header, 4);
                        le32(header, static_cast<uint32_t>(nl));
                    }
                    header += "data";
                    le32(header, dataBytes);
                    // RIFF's size: everything after its first 8 bytes.
                    uint32_t riff = static_cast<uint32_t>(header.size() - 8 + dataBytes);
                    for (int k = 0; k < 4; ++k) header[4 + k] = static_cast<char>((riff >> (8 * k)) & 0xff);
                    // The samples as they lie in memory: WAV is little-endian, like the Pi and the PC.
                    static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "WAV samples need a little-endian CPU");
                    bool ok = std::fwrite(header.data(), 1, header.size(), out) == header.size();
                    if (pcm16) {
                        std::vector<int16_t> frames(2 * nl);
                        for (size_t i = 0; i < nl; ++i) {
                            frames[2 * i] = sampleToInt16(datal[i]);
                            frames[2 * i + 1] = sampleToInt16(datar[i]);
                        }
                        ok = ok && std::fwrite(frames.data(), sizeof(int16_t), frames.size(), out) == frames.size();
                    } else {
                        std::vector<float> frames(2 * nl);
                        for (size_t i = 0; i < nl; ++i) {
                            frames[2 * i] = static_cast<float>(datal[i]);
                            frames[2 * i + 1] = static_cast<float>(datar[i]);
                        }
                        ok = ok && std::fwrite(frames.data(), sizeof(float), frames.size(), out) == frames.size();
                    }
                    ok = std::fclose(out) == 0 && ok;
                    if (ok) {
                        NLOG(log_, INFO, "Done.");
                        *num_written += 1;
                        try {
                            writeCount();
                            success = true;
                        } catch (const PyError &) {
                            NLOG(log_, ERROR, "Could not write file!");
                            std::remove(filename.c_str());
                        }
                    } else {
                        NLOG(log_, ERROR, "Could not write file!");
                        std::remove(filename.c_str());
                    }
                } else {
                    // A half-written file is copied in from the stick at the
                    // next boot and Csound crashes on it.
                    NLOG(log_, ERROR, "Could not write file!");
                    std::remove(filename.c_str());
                }
            } else {
                NLOG(log_, WARNING, "Not enough room to write file.");
            }
        } else {
            NLOG(log_, WARNING, "Buffer is empty. Nothing valuable to write.");
        }
    } else {
        NLOG(log_, WARNING, "No USB Present -- not storing buffer");
    }
    usb_.umount();
    return success;
}

}  // namespace neb
