// proxy - the smallest Nebulae program: a template for C/C++ programs of the
// "programs" bank (as Supercollider/Proxy/proxy.sc is for the SC bank).
//
// It passes the two audio inputs to the two outputs, times one value it gets
// over OSC. Copy this folder, rename it, and put your sound in process().
//
//   proxy --port 3022 [-z <frames>] [-Z <frames>] [--alsa <device> -r <rate>] [file.prog]
//
// What every program needs (Programs/README.md):
//   - Nebulae starts it with --port <oscport of the .prog> and the .prog's
//     path (and -z/-Z when the .prog has them, --alsa and -r on the card), and
//     stops it with SIGTERM;
//   - neb::Audio (Programs/common/neb_audio.h) gives it its audio, through
//     JACK (connected to the card's ports) or on the card itself: process()
//     runs in one audio thread;
//   - it listens for OSC floats on 127.0.0.1:<port>. Which knob sends which
//     path is written in the .prog (send: lines), not here.

#include <lo/lo.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <string>
#include <unistd.h>

#include "neb_audio.h"

namespace {

std::atomic<float> level{1.0f};  // /level, 0..1 (proxy.prog: blend)

volatile sig_atomic_t quit = 0;

// The sound: nframes samples per channel, in the audio thread.
void process(const float* const* in, float* const* out, int nframes) {
  float gain = level.load();
  for (int c = 0; c < 2; ++c) {
    for (int i = 0; i < nframes; ++i) {
      out[c][i] = in[c][i] * gain;
    }
  }
}

neb::Audio audio;

// One OSC float -> the atomic given as user data.
int onFloat(const char*, const char*, lo_arg** argv, int, lo_message, void* data) {
  static_cast<std::atomic<float>*>(data)->store(argv[0]->f);
  return 0;
}

void onSignal(int) { quit = 1; }

}  // namespace

int main(int argc, char** argv) {
  std::string port = "3022";
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--port") && i + 1 < argc) port = argv[++i];
  }
  std::signal(SIGTERM, onSignal);
  std::signal(SIGINT, onSignal);

  // OSC: one method per path
  lo_server_thread osc = lo_server_thread_new(port.c_str(), nullptr);
  if (!osc) {
    std::fprintf(stderr, "proxy: cannot listen for OSC on port %s\n", port.c_str());
    return 1;
  }
  lo_server_thread_add_method(osc, "/level", "f", onFloat, &level);
  lo_server_thread_start(osc);

  if (!audio.Open(argc, argv, "proxy", 2, 2, process)) {
    lo_server_thread_free(osc);
    return 1;
  }
  std::fprintf(stderr, "proxy: running (OSC port %s)\n", port.c_str());

  while (!quit && audio.Running()) {
    usleep(100000);
    audio.Poll();
  }

  audio.Close();
  lo_server_thread_stop(osc);
  lo_server_thread_free(osc);
  return 0;
}
