# Noise measurements

Tools for measuring the Nebulae's output noise, the CPU use and the dropouts.
They are not part of the firmware: copy this folder (and `../cpustat/`) to the
Pi for a measurement. They use the firmware's own scripts from
`/home/alarm/QB_Nebulae_V2/Code` (`wifi.sh`, `quiet.sh`, `spin.sh`, the
`nebio.py` link), so the Pi needs a normal Nebulae firmware.

All of them need a **cable from the output to the input**: they record what
comes out of the Nebulae at its input. Run them as root over ssh (the LAN
cable stays on; Wi-Fi is switched off).

    scp -r measurements alarm@alarmpi.local:/home/alarm/
    ssh alarm@alarmpi.local
    cd /home/alarm/measurements/noise
    sudo bash noise_test.sh start silence      # e.g.
    sudo bash noise_test.sh measure 10 silence
    sudo bash noise_test.sh stop

## The tools

| Tool | Runs on | What it does |
|---|---|---|
| `noise_test.sh` | Pi | Switches off everything that makes noise (Nebulae, sclang, JACK, LEDs, USB, Wi-Fi/BT, services, journal) and plays one test step: digital silence, input through, nebio polling, LEDs, a Csound load, CPU wake-ups; optionally the spinner (`spin=shell`). `stop` puts everything back and starts Nebulae. `measure` runs `noise_measure.py`. The base of the others. |
| `noise_measure.py` | Pi | Records the input and prints the noise per channel: level (rms), noise floor, the strongest tones, the level at the scan and period rates, short pulses. Appends to `/tmp/noise_measure.txt`. `NOISE_JACK=1`: records through JACK (`jack_rec`) when JACK holds the card; `NOISE_KEEP=<file.wav>`: keeps the recording. |
| `noise_engines.sh` | Pi | Live mode's question: what do engines kept running cost? Everything off as `noise_test.sh`, JACK at 32-3-48000, then per case: JACK only, scsynth idle (with/without `-Z`), Pd idle (DSP off/on), Csound with an empty orchestra, all three idle, Csound computing. Noise, CPU (`../cpustat/cpustat.sh`) and xruns per case into `/tmp/noise_engines.txt`. |
| `noise_parts.py` | Pi | The noise of each part of the Pi, one at a time (A B A B A recordings): Wi-Fi, USB, LEDs, SD card, spinner and more. Detached, as the LAN part cuts ssh; results in `/home/alarm/noise_parts/`. |
| `noise_test_load.py` | Pi | The load of a running Nebulae without Nebulae (nebio polling at Nebulae's rates, LEDs, jitter, CPU wake-ups), for `noise_test.sh`'s steps. |
| `noise_compare.sh` | Pi | Noise, CPU and heat of a playing Nebulae, to compare firmwares (also Qu-Bit's original: bash and coreutils only). Results as a tar in `/dev/shm`. |
| `noise_compare_analyze.py` | PC | Compares `noise_compare.sh` results of two firmwares. |

## noise_engines.sh

    sudo bash noise_engines.sh [seconds per case] [case numbers...]

| Case | Running |
|---|---|
| 1 | JACK only |
| 2 | + scsynth idle |
| 3 | + scsynth idle, `-Z 128` |
| 4 | + Pd idle, DSP off |
| 5 | + Pd idle, DSP on |
| 6 | + Csound, empty orchestra |
| 7 | all idle: scsynth `-Z 128`, Pd DSP off, Csound empty |
| 8 | Csound computing 8 muted voices (one engine in use) |

Without case numbers it runs 1 to 8; a number given more than once runs that
often, in the given order, so A/B comparisons alternate:

    sudo bash noise_engines.sh 10 1 7 1 7                      # 10 s, 1 and 7 twice
    sudo SPIN=shell bash noise_engines.sh 10 1 7 1 7           # with the spinner
    sudo KEEP_DIR=/home/alarm/rec bash noise_engines.sh 10 1 7 # recordings kept

`KEEP_DIR`: the WAV of each case is kept there (`case<n>_<time>.wav`). For
nohlt, switch the power regulator on the web page first (the Pi restarts).

Compare only runs of the same session: the 67 Hz hum varies by about 12 dB
from one boot to the next.

## Results

2026-12-27, live mode's always-on engines: JACK 32, everything quiet, the
cable in. All three engines idle add a 1500 Hz tone (JACK's period rate) +5 dB
with the power regulator off (-107 -> -102 dBFS), only a faint one (about -109)
with spin or nohlt; the total level stays the same; about 6 % of the Pi's CPU;
no xruns. Recordings (with +60 dB copies to listen to):
`D:\nebulae_work\recordings\2026-12-27-engines-noise-cable\`.
