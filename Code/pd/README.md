# Pd patches on the Nebulae

Nebulae sends the controls to the patch as OSC on UDP port 3000, one message
per control: `/start 0.25`. The patch receives them with

```
[netreceive -u -b 3000]
|
[oscparse]
|
[list trim]
|
[route start size density ...]
```

so `/start 0.25` arrives as `start 0.25`. Start from `template.pd`.

Nebulae waits until the patch listens on port 3000, sends every value once,
then only the values that change. A patch's own `[loadbang]` values come
first: Pd reads Nebulae's messages once the patch has loaded.

## The nebconfig block

A patch takes the same nebconfig entries as a program's `.prog`
(`Programs/README.md`), one comment box each, starting with `nebconfig`:

```
nebconfig send:density, pd:feedback, 0, 2
nebconfig page:pitch:note, pd:note, 16, 76, lin, 0.5
nebconfig freeze, momentary, rising
```

Every entry works as in SuperCollider and the programs bank: `send:`, `page:`,
`hold:` and `cv:` lines, button modes, `speed,rawencoder` (`/pd/enc/speed`
steps and clicks, the patch owns the LEDs), `speedleds`, `oscport` (another
port than 3000 for `[netreceive]`), the JACK and kernel entries. The address
`pd:<name>` reaches the patch as `/<name>`. A control without a `send:` line
(or a page) goes to `/<name>` with its value as it is, so a patch without a
block works unchanged. A control with one goes only to its addresses.
`/pd/save 1` comes at a mode change and before a restart; it and
`/pd/enc/...` cannot be reached by a line, and an address of another engine
(`scsynth:...`) is not allowed either (the patch is not started).

## Pd's own buffer (-audiobuf)

```
nebconfig blocksize, 32
nebconfig -audiobuf, 10
```

Without `-audiobuf`, Pd computes in JACK's callback (`pd -callback`): every
block must be done within one JACK period. That works only when `blocksize`
is a multiple of Pd's block (64); at 32 Pd would be silent, so there Nebulae
gives it its own buffer of a period and a block (3 ms at 48 kHz, 128 frames),
with a warning. With `-audiobuf <ms>` (Pd's own flag, 0..1000), JACK's
callback only fills and empties Pd's ring buffer and wakes Pd, which computes
a block when one fits: still in step with JACK, but with room for a heavy
block. Pd's own delay is the buffer plus one block (3 ms: 192 frames, 4 ms).
Pd needs a buffer of one block (less is silent); Nebulae keeps one block more,
as Pd's messages (a `soundfiler` read, a burst of messages) run in its audio
thread between blocks. A smaller `-audiobuf` is raised to that, with a
warning. Measured on the Pi: `Resources/engine_build/puredata/test/run.sh`.

## Older patches

Patches written for the old link, a TCP `[netreceive 3000]`, keep working:
when one is loaded, Nebulae writes a converted copy next to it
(`.<name>.osc.pd`, hidden) and starts that one. The original is not changed.
Only that `[netreceive 3000]` is converted; any other `[netreceive]` or
`[netsend]` in the patch stays as it is.

A patch is started unconverted, and gets no values, when the conversion is
not safe: more than one `[netreceive 3000]`, something connected into it, or
its connection-count outlet in use. The log says which.
