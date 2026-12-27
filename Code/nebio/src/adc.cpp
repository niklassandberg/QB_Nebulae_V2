#include "adc.h"

#include <fcntl.h>
#include <linux/spi/spidev.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstring>

#include "log.h"

namespace nebio {

Mcp3208::~Mcp3208() { Close(); }

bool Mcp3208::Open(const std::string &aDevice, uint32_t aSpeedHz) {
    Close();
    mFd = ::open(aDevice.c_str(), O_RDWR);
    if (mFd < 0) {
        LogError("could not open %s", aDevice.c_str());
        return false;
    }
    uint8_t mode = SPI_MODE_0;
    uint8_t bits = 8;
    mSpeedHz = aSpeedHz;
    if (ioctl(mFd, SPI_IOC_WR_MODE, &mode) < 0 || ioctl(mFd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0 ||
        ioctl(mFd, SPI_IOC_WR_MAX_SPEED_HZ, &mSpeedHz) < 0) {
        LogError("could not configure %s", aDevice.c_str());
        Close();
        return false;
    }
    return true;
}

void Mcp3208::Close() {
    if (mFd >= 0) ::close(mFd);
    mFd = -1;
}

bool Mcp3208::ReadAll(uint16_t aCodes[8]) {
    if (mFd < 0) return false;
    uint8_t tx[8][3];
    uint8_t rx[8][3];
    spi_ioc_transfer xfer[8];
    int chans[8];
    int n = 0;
    for (int ch = 0; ch < 8; ++ch)
        if (mMask & (1u << ch)) chans[n++] = ch;
    if (n == 0) return true;
    std::memset(xfer, 0, sizeof(xfer));
    std::memset(rx, 0, sizeof(rx));
    for (int i = 0; i < n; ++i) {
        int ch = chans[i];
        // Start bit + single-ended, channel split over two bytes (see MCP3208.py).
        tx[i][0] = 0b110 | (ch > 3 ? 1 : 0);
        tx[i][1] = static_cast<uint8_t>((ch & 3) << 6);
        tx[i][2] = 0;
        xfer[i].tx_buf = reinterpret_cast<unsigned long>(tx[i]);
        xfer[i].rx_buf = reinterpret_cast<unsigned long>(rx[i]);
        xfer[i].len = 3;
        xfer[i].speed_hz = mSpeedHz;
        xfer[i].bits_per_word = 8;
        xfer[i].cs_change = i < n - 1 ? 1 : 0;  // release CS between conversions
    }
    // SPI_IOC_MESSAGE(n) needs a compile-time n in C++; same request number:
    const unsigned long request = _IOC(_IOC_WRITE, SPI_IOC_MAGIC, 0, SPI_MSGSIZE(n));
    if (ioctl(mFd, request, xfer) < 0) return false;
    for (int i = 0; i < n; ++i) aCodes[chans[i]] = ((rx[i][1] << 8) | rx[i][2]) & 0xFFF;
    return true;
}

}  // namespace nebio
