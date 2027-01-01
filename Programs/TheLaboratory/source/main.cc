// The Laboratory: a 2-minute stereo record buffer played as a loop, recorded
// and reset as the granular looper's (Programs/TheLaboratory/thelaboratory.prog).
// The sound is in looper.h.
//
//   thelaboratory --port 3023 [file.prog] [--no-connect] [-z <frames>] [-Z <frames>]
//                 [--alsa <device> -r <rate>]
//
// Its audio through JACK or on the card (Programs/common/neb_audio.h).

#include <lo/lo.h>
#include <sys/mman.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <unistd.h>

#include "looper.h"
#include "neb_audio.h"

namespace {

// Levels from Nebulae (the .prog's send: lines).
std::atomic<float> record{0.0f};     // record button, latching
std::atomic<float> fileHeld{0.0f};   // file button held (filestate)
std::atomic<float> start{0.0f};
std::atomic<float> speed{1.0f};      // -1..1
std::atomic<float> mix{1.0f};        // 0 = input, 1 = loop

// Rising edges of reset, counted in the OSC thread so a short trigger is
// never missed between two periods. With file held it clears the buffer.
std::atomic<unsigned> resets{0};
std::atomic<unsigned> clears{0};

std::unique_ptr<Looper> looper;
unsigned resetsDone = 0;   // audio thread only
unsigned clearsDone = 0;

volatile sig_atomic_t quit = 0;

void process(const float* const* in, float* const* out, int nframes) {
  Looper& l = *looper;
  unsigned c = clears.load();
  if (c != clearsDone) {
    clearsDone = c;
    l.clear();
  }
  l.setRecording(record.load() >= 0.5f);
  unsigned r = resets.load();
  if (r != resetsDone) {
    resetsDone = r;
    l.reset();
  }
  l.setStart(start.load());
  l.setSpeed(speed.load());
  float wet = mix.load();
  wet = wet < 0 ? 0 : (wet > 1 ? 1 : wet);

  for (int i = 0; i < nframes; ++i) {
    float x[2] = {in[0][i], in[1][i]}, y[2];
    l.process(x, y);
    for (int ch = 0; ch < 2; ++ch) out[ch][i] = x[ch] * (1 - wet) + y[ch] * wet;
  }
}

neb::Audio audio;

int onLevel(const char*, const char*, lo_arg** argv, int, lo_message, void* data) {
  static_cast<std::atomic<float>*>(data)->store(argv[0]->f);
  return 0;
}

int onReset(const char*, const char*, lo_arg** argv, int, lo_message, void*) {
  static bool high = false;  // OSC thread only
  bool now = argv[0]->f >= 0.5f;
  if (now && !high) (fileHeld.load() >= 0.5f ? clears : resets).fetch_add(1);
  high = now;
  return 0;
}

void onSignal(int) { quit = 1; }

}  // namespace

int main(int argc, char** argv) {
  std::string port = "3023";
  bool autoconnect = true;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--port") && i + 1 < argc) port = argv[++i];
    if (!std::strcmp(argv[i], "--no-connect")) autoconnect = false;
  }
  std::signal(SIGTERM, onSignal);
  std::signal(SIGINT, onSignal);

  lo_server_thread osc = lo_server_thread_new(port.c_str(), nullptr);
  if (!osc) {
    std::fprintf(stderr, "thelaboratory: cannot listen for OSC on port %s\n", port.c_str());
    return 1;
  }
  lo_server_thread_add_method(osc, "/record", "f", onLevel, &record);
  lo_server_thread_add_method(osc, "/file_held", "f", onLevel, &fileHeld);
  lo_server_thread_add_method(osc, "/start", "f", onLevel, &start);
  lo_server_thread_add_method(osc, "/speed", "f", onLevel, &speed);
  lo_server_thread_add_method(osc, "/mix", "f", onLevel, &mix);
  lo_server_thread_add_method(osc, "/reset", "f", onReset, nullptr);

  // The buffer at the audio's rate, allocated and locked before the audio
  // starts: no page faults in the real-time thread.
  auto prepare = [](int aRate) {
    looper = std::make_unique<Looper>(static_cast<double>(aRate));
    if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0)
      std::fprintf(stderr, "thelaboratory: could not lock memory, the buffer may page\n");
  };
  lo_server_thread_start(osc);
  audio.SetConnect(autoconnect);
  if (!audio.Open(argc, argv, "thelaboratory", 2, 2, process, prepare)) {
    lo_server_thread_free(osc);
    return 1;
  }
  std::fprintf(stderr, "thelaboratory: running (%d Hz, period %d, %.0f s buffer, OSC port %s)\n",
               audio.SampleRate(), audio.Period(), Looper::kSeconds, port.c_str());

  while (!quit && audio.Running()) {
    usleep(100000);
    audio.Poll();
  }

  audio.Close();
  lo_server_thread_stop(osc);
  lo_server_thread_free(osc);
  return 0;
}
