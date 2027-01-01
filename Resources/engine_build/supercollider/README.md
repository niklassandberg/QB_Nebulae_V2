# SuperCollider (supercollider-headless)

SuperCollider 3.14.1 from its git tag, headless (no IDE, no Qt), JACK,
libscsynth on. See `PKGBUILD`; plugins in `plugins/`.

## Own buffer on JACK (`jack-own-buffer.patch`)

Without it, scsynth computes inside JACK's callback: its block size (`-z`)
can be at most JACK's period, and every block, an FFT frame included, must be
done within one JACK period. With JACK at a low period (64) a heavy
instrument then drops out.

The patch gives scsynth a buffer of its own, as Pd's "delay" and Csound's
`-b`: **`-Z <frames>`** (sclang: `s.options.hardwareBufferSize`), which the
JACK driver ignored before.

- `-Z` larger than JACK's period: JACK's callback only copies samples into and
  out of rings. Every `-Z` frames a thread of scsynth's own (real-time, at
  most 49: below JACK's clients and below a real-time kernel's interrupt
  threads at 50, which a heavy chunk above them would hold up) computes all
  `-Z` frames at once, in blocks of `-z`,
  which may now be larger than JACK's period.
- The thread has `-Z` frames of time per chunk, so a spike (all FFTs in one
  block) is absorbed as long as the average fits.
- Latency: `2 × -Z` frames more from input to output (2048 frames = 42.7 ms
  at 48 kHz for `-Z 1024`). Timed OSC bundles still sound at their time: the
  driver moves its OSC clock by the buffer. JACK is told the extra latency
  (port latency), so other clients can align to it.
- `-Z` must be a multiple of JACK's period and of `-z` (both are powers of
  two, as scsynth rounds `-Z` up to one). Otherwise, or with `-Z` at most
  JACK's period, or no `-Z`: scsynth runs in JACK's callback exactly as before.
- A chunk not ready in time plays as silence, and scsynth prints
  `own buffer too small` (at most once a second). JACK's period may change
  while scsynth runs: the buffer starts again with the new period.

### `-Z` while running: `/cmd nebOwnBuffer <frames>`

A new `-Z` without restarting scsynth (Nebulae: an instrument that only
wants another `-Z`). The rings are allocated for `-Z` 8192 (or the start's
`-Z`, if larger), so nothing is allocated while running. At the next chunk
boundary JACK's callback plays silence until the thread has computed all it
was given, then starts again with the new `-Z`: the latency is then `2 × -Z`,
exactly as after a start with it (measured, `test/run.sh`). JACK is told the
new port latency. scsynth answers `/done nebOwnBuffer` when the new `-Z` is in
use; nothing, and `-Z <n> needs a restart` in its log, when it cannot be done
this way: no own buffer running, `-Z` at most JACK's period, not a multiple of
JACK's period and the block size, or above the maximum. `-z` cannot change
while running.

Code: `server/scsynth/SC_AudioBuffer.h` (the buffer, no JACK in it: other
drivers can use it later) and `server/scsynth/SC_Jack.cpp` (the JACK driver's
block loop moved into `RunBlocks`, which both ways use).

To change the patch: clone the tag, `patch -Np1 -i jack-own-buffer.patch`, edit,
then `git add server/scsynth && git diff --cached > jack-own-buffer.patch`, and
put its sha256 into `PKGBUILD`.

## Straight on the card, without JACK (`sc-alsa-driver.patch`)

`-H alsa:<device>` (e.g. `-H alsa:hw:0,0`) runs scsynth on the card itself
(`SC_Alsa.cpp`); any other `-H`, or none, keeps JACK. Both drivers are in the
same build: `SC_Jack.cpp`'s `SC_NewAudioDriver` chooses. The ALSA driver has
its own thread at real-time priority 49 (below an RT kernel's interrupt
threads), reads a period from the card, computes it and writes it back. Its
period is `-Z`, else `-z` (rounded to whole blocks); `SC_ALSA_PERIODS` (default
3; 2 is too tight under load) sets the card's buffer in periods. Capture and
playback are linked, so they start together; OSC time comes from a DLL on the
system clock, as in the JACK driver. `/cmd nebOwnBuffer` is JACK's only: a new
`-Z` on the card restarts scsynth. Nebulae chooses it outside live mode
(sclang gets the card from `bootinstr.txt`, `NebInterface.setServerOptions`).
The patch applies after `jack-own-buffer.patch`.

Measured on the Pi 4 (2026-12-31), the same scsynth on JACK 32×3 with `-z 64
-Z 128` (Nebulae's live settings) and on ALSA, 20 synths of 40 `SinOsc`:

| Case | CPU (10 min) | xruns | round trip (frames, cable out → in) |
|---|---|---|---|
| JACK 32×3, `-Z 128` | scsynth 53.3 % + jackd 7.3 % = 60.6 % | 0 | 424 at every start |
| ALSA 128×3 | 48.6 % | 0 | 425–427 (1–3 between starts, none within one) |
| ALSA 64×3 | 53.6 % | 1 | 232–233 |

The round trip is the expected one: a capture period, the queued playback
periods (periods − 1) and about 40 frames of card and codec. Timed OSC bundles
0.25 s apart arrive 12000 ± 1 frames apart (one start: ±6 once). Scripts: the
session's `scalsa.sh`, `scrtt.sh`, `sctiming.sh`, `sclong2.sh` (not in the
repository).

## Tests (`test/`)

`test/run.sh` builds `scbuftest` (a JACK client measuring scsynth from
outside) and runs scsynth on a JACK server without a sound card (`jackd -d
dummy`), at JACK period 64. Needs jack2 and jack-example-tools; the paths to
scsynth/sclang come from `SC_INST` (default `~/scbuf/install`, the WSL build; `SC_INST=/usr` on the Nebulae).

Results in WSL (Arch, x86, no real-time scheduling), 2026-12-26:

| Case | Expected | Result |
|---|---|---|
| no `-Z`, impulse through `\thru` | 0 frames | 0 |
| `-Z 64` (= JACK's period) | no own buffer, 0 | 0 |
| `-Z 512` | 1024 frames | 1024 |
| `-Z 1024`, `-z 256` (block larger than JACK's period) | 2048 frames | 2048 |
| JACK's period 64 → 128 while `-Z 512` runs | buffer restarts, 1024 | 1024 |
| timed bundles, no `-Z` / `-Z 512` / `-Z 1024 -z 256` | the same as without `-Z` (a wrong OSC clock would be off by `-Z` + 64 frames) | within one JACK period in all three, −11..−64 frames over several runs (the test reads two clocks one after the other) |
| 50 synchronized 16384-point FFTs, 6 s | no `-Z`: xruns | 66 xruns; `-Z 2048`: 0 xruns |
| 150 of them | larger `-Z` needed | `-Z 2048`: 340 late periods; `-Z 8192`: clean |
| `/quit` with and without `-Z` | clean exit | exit code 0 |

`/cmd nebOwnBuffer` (WSL, 2026-12-29), started with `-Z 512`, JACK period 64:

| Case | Expected | Result |
|---|---|---|
| → 256, → 1024, → 512 while running | `/done`; 512, 2048, 1024 frames | `/done`; 512, 2048, 1024 |
| → 100 (not a multiple), → 64 (= JACK's period) | no `/done`, "needs a restart", the -Z stays | so; still 1024 |
| `-z 256 -Z 1024`, → 512, → 2048 | 1024, 4096 frames | 1024, 4096 |
| timed bundles after → 256 | on time | −57..−70 frames (the test's clock offset, as without) |
| → 1024, then JACK's period 64 → 128 | the buffer restarts with the new -Z: 2048 | 2048 |
| on the Pi 4 (JACK 32, `jack_iodelay` through a test scsynth): start 128, → 64, → 256, → 128 | 288, 160, 544, 288 frames round trip (as after restarts) | 288, 160, 544, 288 |
| all the cases above | unchanged | unchanged |

On the Pi 4 (scsynth built from the patch, run as root beside Nebulae on its
own JACK server, `JACKD_OPTS="-R -P 70"`: the own thread runs real time),
2026-12-26:

| Case | Result |
|---|---|
| latency: no `-Z` / `-Z 64` / `-Z 512` / `-Z 1024 -z 256` | 0 / 0 / 1024 / 2048 frames |
| JACK's period 64 → 128 while `-Z 512` runs | restarts, 1024 |
| timed bundles, all three ways | −161..−180 frames, the same in all (the test's clock offset) |
| 10 synchronized 16384-point FFTs, 6 s | no `-Z`: 328 xruns; `-Z 2048` and `-Z 8192`: 0 |
| 25 of them | no `-Z`: 746 xruns; `-Z 2048`: 0 xruns, 160 late periods; `-Z 8192`: 0 |
| `/quit` | clean exit |

Run there: `sudo env SC_INST=<scsynth install> SC_PLUGINS=/usr/lib/SuperCollider/plugins
JACKD_OPTS="-R -P 70" SPIKE_SYNTHS="10 25" SPIKE_Z="2048 8192" bash test/run.sh`
(the synth defs from `defs.scd` in `/tmp/scb/defs`, or sclang in `SC_INST`).

Without real-time scheduling (WSL) the own thread is sometimes delayed by the
system (a few late periods at `-Z 2048`); on the Nebulae it runs real time at
49. scsynth's real-time memory (`-m`) must hold every `LocalBuf`:
stock scsynth crashes in `FFT_Ctor` when it runs out (the tests use `-m
524288`).
