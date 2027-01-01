# SuperCollider patches

A `.scd` patch starts with a nebconfig block inside a comment. sclang never sees the block:

```
/*
nebconfigbegin
blocksize,128
speed,rawencoder
freeze,latching,rising
nebconfigend
*/
```

The keys are the same as for every instrument (`Code/nebulae/src/nebconfig.cpp`). The speed and pitch encoders can each be one of three kinds:

| Kind | Declared with | Who handles the encoder |
|---|---|---|
| hybrid | nothing (the default) | Python. The patch gets the value from a `send:speed,...` line, like any control. |
| pages | `page:` lines (see `Pages/pages.scd`, `Programs/README.md`) | Python: pages, LEDs and CV target. The patch reads `NebCtl.kr(\name)`. |
| rawencoder | `speed,rawencoder` | The patch: its steps, click, value and LEDs. |

## The server's block size and own buffer (-z, -Z)

Two keys of the block are SuperCollider's own:

```
blocksize,64     JACK's period (as for every engine)
-z,256           the server's block size (scsynth -z): 16 .. 1024, default 64
-Z,1024          the server's own buffer in frames (scsynth -Z): 0 (default) or 64 .. 16384
```

Without `-Z`, scsynth computes in JACK's callback: every block must be done within one JACK period, and `-z` can be at most `blocksize` (a larger one is set back to it, with a warning). With `-Z` larger than `blocksize`, scsynth computes `-Z` frames at a time in a thread of its own, so a heavy patch (an FFT) does not drop out at a small JACK period; `-z` may then be larger than `blocksize`. It costs `2 x -Z` frames of latency; timed bundles still sound at their time. `-Z` must be a multiple of `blocksize` and of `-z`, else there is no own buffer (a warning). Example: `blocksize,32`, `-z,64`, `-Z,128`: scsynth computes 2 blocks of 64 per 128 frames of time, so one slow block is fine as long as both together fit (e.g. 74 + 50 frames' worth of time < 128); more gives "own buffer too small" in sclang's log (`journalctl -u sclang`) and a short silence. Details: `Resources/engine_build/supercollider/README.md` (it needs that SuperCollider package, 3.14.1-2).

Nebulae writes both to `Code/config/bootinstr.txt` before the patch, and sclang sets them on the server (`s.options.blockSize`, `s.options.hardwareBufferSize`) before it boots; a patch with other values restarts scsynth, as other JACK settings do. Without Nebulae they are ordinary server options: `s.options.hardwareBufferSize = 1024` gives scsynth `-Z 1024`.

## Routes

Nebulae sends a control to the patch through its `send:` lines (and the pages through their `page:`/`hold:` lines). The address is `scsynth:<name>` or `sclang:<name>`:

```
send:pitch,scsynth:freq,32.703,1046.502,exp   straight onto a scsynth control bus, scaled
send:reset,sclang:pluck,0,1                   to sclang as /sclang/pluck: NebInterface.onBusChange(\pluck, { |v| ... })
send:file,scsynth:trig,0,1,raw                the value as it is (a counter: file,incremental)
```

Curves: `lin` (default), `exp`, `int`, `raw`; min > max turns the control around. A SynthDef reads any of them with `NebCtl.kr(\name)`; a name with both a `scsynth:` and a `sclang:` line gets the bus from scsynth and the callback in sclang. A control without a line is not sent: every control the patch uses needs its line (only Pd and Csound get `/<name>` for a control without one). Nebulae's own messages (`/sclang/save`, `enc/...`, `loadScFile`, `hasbeenloaded`, `quit`, `free`, `blockSize`, `ownBuffer`; in Pd under `/pd`, in a program under its name) cannot be reached by a line, and an address of another engine is not allowed: such a patch is not loaded. Examples: `Routes/routes.scd`, `Sine/sine.scd`, `Tape/tape.scd`.

The nebconfig block and the code that reads it are the same as for a Pd patch and a program's `.prog` (`Programs/README.md`); only the address's targets are the bank's own.

## rawencoder

A raw encoder works as in the other banks (`Programs/README.md`). In secondary controls and the instr selector, Python takes the encoder back.

```supercollider
NebInterface.rawEncoder(\speed,
    onStep:  { |steps| ... },     // -1 / 1, or -n / n when turned fast
    onClick: { |state| ... });    // 1 pressed, 0 released
NebInterface.led(\speed_pos, 4095, 0, 0);    // r, g, b 0..4095
NebInterface.encoderClick(\pitch, { |state| ... });   // any encoder, click only
```

OSC used underneath:
- From nebio to sclang (port 3010): `/sclang/enc/<name> i` and `/sclang/enc/<name>/click i`.
- From sclang to nebio (port 3011): `/neb/led/<speed|pitch>_<pos|neg> r g b`.

## Saved values

Each patch has its own file, `/home/alarm/sc/<patch>.state`, next to its `.scd`. It is written 1 s after the last change, and at once on `/sclang/save` (Nebulae sends it before a restart). A newer copy on the USB stick replaces it.

```supercollider
~cutoff = NebInterface.stateAt(\cutoff, 1000);   // saved value, or the default
NebInterface.statePut(\cutoff, ~cutoff);

NebInterface.initSettings([[\speed, 1.0], [\reverb, 0.0]]);  // after init, before the SynthDefs
NebSetting.kr(\speed);                  // in a SynthDef
NebInterface.setSetting(\speed, v);     // sets the bus and saves it
NebInterface.setting(\speed);
```

Python saves the encoder pages separately, in `<patch>.pages`.
