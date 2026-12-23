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
| hybrid | nothing (the default) | Python. The patch gets the value from an `osc:speed,...` line, like any control. |
| pages | `page:` lines (see `Pages/pages.scd`, `Programs/README.md`) | Python: pages, LEDs and CV target. The patch reads `NebCtl.kr(\name)`. |
| rawencoder | `speed,rawencoder` | The patch: its steps, click, value and LEDs. |

## Routes

Nebulae sends a control to the patch through its `osc:` lines (and the pages through their `page:`/`hold:` lines):

```
osc:pitch,/scsynth/freq,32.703,1046.502,exp   straight onto a scsynth control bus, scaled
osc:reset,/sclang/pluck,0,1                   to sclang: NebInterface.onBusChange(\pluck, { |v| ... })
osc:file,/scsynth/trig,0,1,raw                the value as it is (a counter: file,incremental)
```

Curves: `lin` (default), `exp`, `int`, `raw`; min > max turns the control around. A SynthDef reads any of them with `NebCtl.kr(\name)`; a name with both a `/scsynth/` and a `/sclang/` line gets the bus from scsynth and the callback in sclang. A control without a line goes to `/<name>` with its value as it is, as in every bank: sclang gets `/start 0.25` (for an `OSCdef`) and scsynth gets it on its bus (`NebCtl.kr(start)`). Nebulae's own messages (`/sclang/save`, `enc/...`, `loadScFile`, `hasbeenloaded`, `quit`, `free`; in Pd under `/pd`, in a program under its name) cannot be a route: a patch that uses one is not loaded. Examples: `Routes/routes.scd`, `Sine/sine.scd`, `Tape/tape.scd`.

The nebconfig block and the code that reads it are the same as for a Pd patch and a program's `.prog` (`Programs/README.md`); only where a path goes is the bank's own.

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
