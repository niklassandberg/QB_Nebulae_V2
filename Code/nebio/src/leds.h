// PCA9685 LED driver (I2C) + reset LED (GPIO 12 software PWM). Nebulae stages
// values and commits; the LED thread writes the changed channels.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "gpio.h"

namespace nebio {

class Pca9685 {
public:
    ~Pca9685();
    // quiet: no error log (the LED thread's retries).
    bool open(const char *bus, int address, double pwmFreqHz, bool quiet = false);
    void close();
    bool ok() const { return fd_ >= 0; }
    // Writes OFF values for channels [first, last] in one transaction (pulses
    // start at 0, or at channel * 256 with stagger; 4095 and 0 use the full
    // OFF/ON bit, so those outputs are static).
    bool writeRange(const int *offValues, int first, int last, bool stagger);

private:
    bool writeReg(uint8_t reg, uint8_t value);
    bool readReg(uint8_t reg, uint8_t &value);
    int fd_ = -1;
};

class Leds {
public:
    static Leds &instance();

    int init();
    void shutdown();

    void setButton(int id, double brightness);
    void setRgb(int id, double r, double g, double b, double brightness);
    void commit();
    void animation(const std::string &color, const std::string &behavior);
    void animationStop();
    void setDim(double dim);
    // File and freeze LEDs: on from half brightness, else off.
    void setNoPwm(bool on);
    void setStagger(bool on);
    // A bar on the five button LEDs (record, file, source, reset, freeze):
    // 0..1, the LED at the bar's end dimmed in between; < 0: off, the LEDs
    // back to whoever drives them. Over the UI's values and an animation.
    // seconds > 0: off by itself that long after the last call.
    void setProgress(double fraction, double seconds = 0);
    // One point on the same five LEDs instead of a bar: position 0..1 (0 =
    // record, 1 = freeze), spread 0..1 how far it fades to the neighbours.
    // Shares the bar's takeover: either one is shown.
    void setPoint(double position, double spread, double seconds = 0);
    // Off while Nebulae needs the button LEDs itself (instr selector,
    // secondary controls): the bar or point is kept, not shown.
    void setProgressShown(bool shown);

    // Remembered always, shown while sclang owns the LED.
    void setScRgb(int id, double r, double g, double b);
    void setScOwned(int id, bool owned);
    void clearSc();  // new instrument: forget the engine's colours

private:
    Leds() = default;
    void run();
    void runResetPwm();
    void renderAnimation(int out[16], int &resetDuty);
    void showRgb(int id, const int off[3]);  // caller holds mutex_

    Pca9685 pca_;
    GpioLines resetLed_;
    std::thread thread_;
    std::thread pwmThread_;
    std::atomic<bool> running_{false};
    // The PCA9685 is open (pca_ is the LED thread's once it runs).
    std::atomic<bool> pcaOpen_{false};
    std::atomic<bool> stop_{false};

    std::mutex mutex_;
    std::condition_variable cv_;
    bool dirty_ = false;
    int staged_[16];
    int committed_[16];
    int written_[16];
    bool writtenValid_ = false;

    // sclang's RGB colours (as PCA9685 off values), guarded by mutex_
    int scRgb_[4][3];
    bool scValid_[4] = {false, false, false, false};
    bool scOwned_[4] = {false, false, false, false};

    // Animation
    bool animating_ = false;
    double animColor_[3] = {0, 0, 0};
    int animBehavior_ = 0;  // 0 cycle, 1 pulse, 2 rainbow

    // Reset LED: duty in percent the pin is HIGH (LED is active low), as RPi.GPIO PWM.
    std::atomic<int> uiResetDuty_{100};
    std::atomic<int> animResetDuty_{100};
    std::atomic<double> dim_{1.0};
    std::atomic<bool> noPwm_{false};
    std::atomic<bool> stagger_{false};
    void setBar(double fraction, double spread, double seconds);

    double progress_ = -1.0;  // mutex_
    double pointSpread_ = -1.0;  // mutex_; < 0: a bar, else a point
    bool progressShown_ = true;  // mutex_
    bool progressTimed_ = false;  // mutex_
    std::chrono::steady_clock::time_point progressUntil_;  // mutex_
    bool staggered_ = false;  // LED thread only: channels written staggered
    std::mutex pwmMutex_;
    std::condition_variable pwmCv_;
};

}  // namespace nebio
