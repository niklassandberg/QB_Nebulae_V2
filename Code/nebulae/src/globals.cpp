#include <chrono>
#include <random>
#include <thread>

#include "nebio_api.h"

namespace neb {

namespace {
class SystemClock : public Clock {
public:
    double time() override {
        using namespace std::chrono;
        return duration<double>(system_clock::now().time_since_epoch()).count();
    }
    void sleep(double aS) override { std::this_thread::sleep_for(std::chrono::duration<double>(aS)); }
};

class SystemRandom : public Random {
public:
    int randint(int aA, int aB) override { return std::uniform_int_distribution<int>(aA, aB)(mGen); }
    double random() override { return std::uniform_real_distribution<double>(0.0, 1.0)(mGen); }

private:
    std::mt19937 mGen{std::random_device{}()};
};

SystemClock gSystemClock;
SystemRandom gSystemRandom;
NebioC *gNebio = nullptr;
Clock *gClock = &gSystemClock;
Random *gRandom = &gSystemRandom;
}  // namespace

NebioC &TheNebioC() {
    if (!gNebio) throw PyError("RuntimeError", "setNebioC() not called");
    return *gNebio;
}
Clock &TheClock() { return *gClock; }
Random &random() { return *gRandom; }
void SetNebioC(NebioC *aC) { gNebio = aC; }
void SetClock(Clock *aC) { gClock = aC ? aC : &gSystemClock; }
void SetRandom(Random *aR) { gRandom = aR ? aR : &gSystemRandom; }

}  // namespace neb
