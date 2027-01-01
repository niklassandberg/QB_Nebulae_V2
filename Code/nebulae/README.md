# Nebulae (C++)

All Python control handlers (`controlhandler.py`, `controlhandlerEncoders.py`,
`controlhandlerSC.py`, `controlhandlerProg.py`, `controlhandlerPD.py`) and
the classes they use (here called **B**), translated to C++ (**W**),
with tests that run both on the same scenarios and require identical
results. The Python originals are removed now; this is Nebulae.

The port was faithful first, then the Python shape was taken out with these
tests as the safety net: Nebulae uses plain C++ types (`neb::Value` is only
the scenario runner's, `tests/cpp/value.h`).

## Source layout

Includes are relative to `src/` (`#include "enginemix/gainramp.h"`).

| Directory | What it holds |
|---|---|
| `src/` | `nebulae.*` (the main program: boot instrument, loads, the run loop), `main_*.cpp` (the programs) |
| `src/engines/` | the engines: `Engine` and its Csound, SC, Pd and program classes, the engine set and options, the conductor (Csound's orchestra), compute priorities |
| `src/enginemix/` | the engines' mix on JACK in live mode: fades, the gain ramp, the first-sound detection |
| `src/controls/` | the panel's controls: control handlers per engine, inputs, encoders and pages, button combinations, calibration |
| `src/config/` | settings: `configsettings.txt`, live mode, the instruments' nebconfig, saved control values, the boot instrument |
| `src/ui/` | the UI (LEDs, modes), the device config page (`configpage`), the loop profiler |
| `src/host/` | what only the machine knows: `NebulaeHost` / `PiHost`, nebio, the ALSA mixer, the stick, the kernel switch, the test injection |
| `src/util/` | small shared parts: text files, numbers, logging, fatal stop, asserts, the WAV writer |

## B → W

The Python files are removed (git history: `Code/nebulae/*.py`; this folder
was `cpp_port/`), except the ones the web pages import, now in
`Code/web/NebFile`: `configsettings.py`, `textfile.py`, `fatal.py`,
`nebconfig.py`, `classlogger.py`, `neb_globals.py`. `nebio.py` and `nebmixer.py` are in `Code/python_test_that_needs_to_be_cpp` for
the Python tools (`hwtest.py`, `ledwalk.py`, the noise scripts).

| Python (B) | C++ (W) | |
|---|---|---|
| `control.py`: `addHysteresis`, `AdcData`, `StaticData`, `HybridData`, `RawEncoderData`, `CommChannel`, `ControlChannel` | `src/controls/control.*` | |
| `digitaldata.py`: `DigitalData` | `src/controls/digitaldata.*` | |
| `switch.py`, `shiftregister.py` | `src/controls/inputs.*` | the ADCs are read from `nebio::adc_codes()` in `control.*` |
| `nebio.py` (inputs, SC/OSC/PD, gate and rate settings, LEDs), `leddriver.py`: `Color`, `LedDriver` | `src/host/nebio.*` | |
| `encoderpages.py`: `scale`, `pulse`, `Page`, `EncoderPages`, `PageState` | `src/controls/encoderpages.*` | |
| `settings.py`: `SettingManager` | `src/config/settings.*` | |
| `wavewriter.py`: `WaveWriter` | `src/util/wavewriter.*` | |
| `nebmixer.py` | `src/host/nebmixer.*` | |
| `configsettings.py` | `src/config/configsettings.*` | |
| `classlogger.py` | `src/util/classlogger.*` | formatting and levels; not the crash hooks |
| `nconfig.py` (configparser) | `src/config/nconfig.*` | |
| `nebconfig.py`: `NebConfig` (block, `entry`, `value`, `asDict`, `encoderType`, `outputPeriod`, `encoderPages`, `holdPages`, `cvTargets`, `oscBindings`, `oscPort`, `speedLeds`, the SC routes: `routeNames`, `scsynthBuses`, `reservedRoutes`, `scRoutes`) | `src/config/nebconfig.*` | also the `.pd` comment boxes, the JACK (`blockSize`, `nPeriods`, `sampleRate`), `kernel` and `run` keys |
| `controlhandler.py`: `ControlHandler` | `src/controls/controlhandler.*` | the Csound bank; settings dir, WAV writer and the writing thread in `HandlerEnv` |
| `controlhandlerEncoders.py`: `EncoderControlHandler` | `src/controls/controlhandlerEncoders.*` | |
| `controlhandlerSC.py`: `SCControlHandler` | `src/controls/controlhandlerSC.*` | `/proc/net/udp` paths in `udpTables` |
| `controlhandlerProg.py`: `ProgControlHandler` | `src/controls/controlhandlerProg.h` | only its mode name |
| `controlhandlerPD.py`: `PDControlHandler` | `src/controls/controlhandlerPD.h` | its mode name and `/pd` |
| `textfile.py`: UTF-8 (BOM, any line end) or `fatal` | `src/util/textfile.*` | Python's strict decoder rejects the same bytes |
| `filehandler.py`: `FileHandler` | `src/host/filehandler.*` | |
| `conductor.py`: `Conductor` | `src/engines/conductor.*` | the csd log path in `logPath` |
| `ui.py`: `UserInterface` | `src/ui/ui.*` | `systemctl` through `ui::popen` |
| `scripts.py`: `ScriptHandler` | `src/ui/configpage.*` | processes and threads through `scripts::popen`, `runStatus`, `startThread` |
| `encoder.py`: `EncoderWorker` | `src/controls/encoder.h` | |
| `nebulae.py`: `Nebulae` | `src/nebulae.*`, `src/host/pihost.*`, `src/main_nebulae.cpp` | what only the machine knows behind `NebulaeHost` (Pi: `PiHost`, simulator: `SimHost`); the run loop as `step()` |
| ctcsound (Csound's own wrapper, not ported) | `src/engines/csoundlib.*` | the Csound library loaded at run time, the performance thread |
| `fileloader.py`: `FileLoader` | `src/host/fileloader.*` | not its unused state machine |
| `kernelswitch.py` | `src/host/kernelswitch.*` | |
| `pdconvert.py` | `src/engines/pdconvert.*` | |
| `logger.py`: `NebLogger` | `src/util/logger.*` | |
| `calibration_collector.py`, `check_calibration.py` | `src/controls/calibration.*`, `src/main_check_calibration.cpp` | |
| `bootleds.py` | `src/main_bootleds.cpp` | 10 ms per frame (Python's loop was its own frame rate) |
| `loopprofile.py` | `src/ui/loopprofile.*` | passes per second and pass times (no cProfile in C++) |
| `endtimer.py` | `src/util/endtimer.h` | |
| `fatal.py`: stop on a file that is not UTF-8 | `src/util/fatal.*` | LEDs, stick, journal, exit behind `fatal::Backend` |
| numbers in text, `str.strip()` | `src/util/textnum.*` | `std::from_chars`/`to_chars`: no `_` in numbers; strip keeps Unicode spaces (pasted text), not `\x1c`-`\x1f` |

Everything outside goes through interfaces in `src/host/nebio_api.h`: nebio's C
functions (`NebioC`), Csound's channels, the clock and random numbers, and in
`nebmixer.h`/`wavewriter.h` libasound and the USB stick. `src/host/real_backends.cpp`
has the production ones (nebio's `include/nebio.h`, libasound); it is
compiled, not run by the tests.

Not ported, as nothing calls it: `DigitalData.ogGetValue`, `averageInput`,
`AdcData.evaluateNoise`/`getAltValue`, `SettingManager.offloadWrite`.

## The tests

A scenario (`tests/scenarios/*.txt`) is a list of operations, one per line:
set an ADC code or a GPIO level, move the clock, make an object, call a
method. `tests/cpp/runner.cpp` plays it against the port and prints a trace
with every result and its Python type (`i:0` is not `f:0.0`). Only the
outermost layer is faked: nebio's C functions, Csound's channels, the clock,
random numbers, file paths. The fakes log every call to nebio, Csound and
libasound into the trace, so a call made in a different order or with another
type is a difference too.

`ctest` (`run_tests.sh`) runs the C++ unit tests (`tests/cpp/unit_tests.cpp`,
the Python semantics) and every scenario against `tests/expected/<name>.txt`.

The expected traces were recorded from the original Python files, which ran
with the same fakes, before they were removed (git history:
`cpp_port/tests/py/`, `cpp_port/tests/compare.py`); the port gave identical traces. If the
behaviour changes on purpose, write the new trace with `scenario_runner
<scenario>` and check the difference by hand before copying it to
`tests/expected/`.

`tests/gen_scenarios.py` writes the `fuzz_*` scenarios: about 20 000 random
operations (knob and CV moves, button and gate edges in every mode, page
steps, number texts), fixed seeds.

### Running

```
# WSL archlinux: g++, cmake
./run_tests.sh ~/nebulae_build
```

### Result (2026-11-13)

24 scenarios, 54 279 trace lines: Python and C++ identical. 26/26 ctest,
28/28 unittest. Also clean with `-fsanitize=address,undefined`.

The handlers: `handler_csound.txt` (Csound's channels back: end of loop,
record status; a file-edit freeze writing the record buffer; secondary
controls; the instrument selector; button modes from the block),
`handler_sc.txt` (encoder sources, pages, hold layers, CV assign, the modes,
the sclang handshakes and its UDP port, an instrument switch) and
`fuzz_handler.txt` (6000 random main-loop passes over three instruments:
button edges, knobs, CV, encoder steps, page turns, mode changes, switches),
`handler_prog.txt` and `fuzz_prog.txt` (the programs bank with audrey's and
miRings' blocks: send: bindings, changes only, the echo hold layers,
playback speed, bad send: lines and ports), `handler_pd.txt` and
`fuzz_pd.txt` (OSC to Pd on port 3000, everything once, then changes only, a
.pd patch's comment boxes),
`nebconfig.txt` the block's parsing and its error messages. The Python runs
give the same trace under any `PYTHONHASHSEED` (checked with 12).

`textfiles.txt` covers the text files: BOM, `\r\n`/`\r`, Unicode spaces and
line separators in every class that reads a file; bytes that are not UTF-8
(Latin-1, overlong, surrogate, > U+10FFFF, cut off, lone continuation) with
`fatal` off (NebFile: `BadTextFile`, read as an unreadable file) and on (a
system file with and without a stick, an instrument's file on the Pi and on
the stick: what is deleted, renamed `.bad` and written to `neb_error.txt`).

## What the tests showed about the originals

Behaviour the port keeps, as the handlers depend on it or it is how the
device behaves today:

- **int or float.** An `AdcData` with `minimum=0` returns the int `0` at the
  bottom of the knob, `HybridData` keeps an int static value int. SC then gets
  `/neb/x` as an int (`[0]`), not a float. The port carries Python's types.
- **`is` instead of `==`.** `source is "hybrid"`, `name is "speed"` work only
  because the handlers pass literals (Python interns them); a name built at
  run time would not match. The port uses `==`.
- **Calibration file.** `gatherOffset("speed")` also reads `speed_alt,...`
  lines (prefix match), the last one wins; a line without a comma ends the
  reading.
- **`scale(..., "int")`** never gives `-0.0` (`round()` is an int).
- **Two hold buttons down in one pass.** `updateHolds()` walks
  `holdButtons()`, a set: its order changes with the hash seed, so each start
  of Nebulae can differ. It matters when two hold buttons count as pressed in
  the same pass: pressed within one scan, or held while `updateHolds()` does
  not run (secondary controls, the instrument selector) or
  over an instrument switch (`setConfig` forgets them). "record" first gives
  the record+file layer, "file" first only the record layer. The port takes
  `HOLD_PINS`' order (record, file, reset, freeze, source); the Python tests
  set the same order (`tests/py/runner.py`).
- **A bad page: line still makes the encoder paged.** `encoderPages()` makes
  the encoder's list before it reads the fields (`setdefault()` first), so an
  encoder whose only page: line is wrong gets an `EncoderPages` without
  pages: it sends nothing (not even its send:speed line), turning it raises
  `IndexError`, `nextPage` `ZeroDivisionError`.

Places where the originals raise (the port raises the same error):

- `WaveWriter`: no `/mnt/memory` → `FileNotFoundError` out of
  `WriteStereoWaveFile`, the stick stays mounted.
- `DigitalData`: incremental with random order and a float maximum →
  `TypeError` (Python 3.12+); a `ShiftRegister` of `None` → `AttributeError`
  on the first read.
- `SettingManager`: a blank line or a line without a comma in
  `defaultnebsettings.txt` → `IndexError`; an `_alt` value from the
  instrument that is not a number before any that is → `UnboundLocalError`;
  after a failed `read()` there are no `mutableSettings`.
- `ControlChannel`: an `init` of `None` (a setting missing from the file)
  → `TypeError`.
- `ControlHandler`: a button in the block with a mode and no edge
  (`freeze,triggered`) or no values (`reset`) → `IndexError`; an `_alt`
  button mode (`file_alt,triggered,rising`) → `UnboundLocalError` from
  `SettingManager` (it reads `_alt` entries as numbers).
- `NebConfig.outputPeriod()`: `ksmps`/`sr` not an int → `ValueError`,
  `sr,0` → `ZeroDivisionError`.

One deliberate fix: `nebmixer.init()` passes the text `"Capture"` to
`snd_mixer_find_selem`, which wants a selem id (libasound then reads past
the text). The real backend looks it up with a proper selem id; the call the
port makes is the same, so the traces are unchanged.

## Threads, speed and long runs

`tests/cpp/thread_tests.cpp` (ctest; build it with `-fsanitize=thread` too;
until the Python was removed also `tests/py/test_threads.py`) puts
`configsettings` under the threads it has on the device. Against the
originals (2026-11-13) three failed, now fixed in both:

- the job thread's `_syncCmdline` (applyAtStart) beside `setPowerRegulator`:
  both wrote `cmdline.txt.new`, `FileNotFoundError` in both, and
  `setPowerRegulator` is not caught in ui.py. Now under their own lock.
- NebFile's CherryPy threads saving at once: `FileNotFoundError` in 918 of
  2400 saves (one temp name). Now a temp file per process and thread.
- a save while Nebulae takes the request: the last save lost in 19-31 % of
  trials (read, then remove). Now claimed by a rename first.
- C++ only: the getters read without the lock (a data race in C++, not in
  Python with its GIL). Now locked; ThreadSanitizer clean.

`tests/bench/` (not in ctest, they take minutes):

```
./scenario_runner tests/bench/main_loop.txt
```

The Python numbers below are from `tests/py/runner.py` (git history).

- `main_loop.txt`: the granular looper's 15 controls, `bench` = passes of
  snapshot, shift register, update() and getValue() of every channel, time
  to stderr (the fake nebio not timed). Per pass, 2026-11-13: PC (i7-4710HQ)
  Python 80.5 us, C++ 9.3 us; Pi 4 (Nebulae playing) Python 295-346 us,
  C++ 28-32 us, about 11 times. Traces identical after 20 000 passes.
- `soak.txt` (both, 1 M passes = 17 min at 1 kHz, plus nebio.sc_send_path_float of every
  value) and `soak_long_cpp.txt` (C++, 10 M = 2.8 h): RSS per chunk to
  stderr. Flat after the first chunks (C++ 9.3 MB; 45.9 MB in the long run,
  the fake's call log; Python 36 MB); traces identical after 1 M passes.
  nebio's own send cache (real library) is not in it.

## Not verified

- The real backends against hardware (`real_backends.cpp` only compiles).
- `ConfigSettings`' background thread running scripts: the tests catch the
  jobs instead (same order and commands).
- numpy's `astype('int16')` of samples outside -1..1 (undefined in numpy);
  the port wraps.
- configparser beyond the cases in `logger_nconfig.txt`.
- `fatal`'s real C++ backend (the Python one is tested on the Pi 4: red
  LEDs, silence, stick report, exit code 3 not restarted).
- `str.lower()` of non-ASCII configparser keys (the port lowers ASCII only).
- The record buffer's thread: the tests run the WAV writing in place
  (`HandlerEnv::runWorker`); the port's own `std::thread` path is not run.
- The handlers with the real nebio: the sclang handshakes and the UDP port
  wait run against the fake clock.
