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
nebconfig osc:density, /feedback, 0, 2
nebconfig page:pitch:note, /note, 16, 76, lin, 0.5
nebconfig freeze, momentary, rising
```

Every entry works as in SuperCollider and the programs bank: `osc:`, `page:`,
`hold:` and `cv:` lines, button modes, `speed,rawencoder` (`/<patch>/enc/speed`
steps and clicks, the patch owns the LEDs), `speedleds`, `oscport` (another
port than 3000 for `[netreceive]`), the JACK and kernel entries. A control
without an `osc:` line (or a page) goes to `/<name>` with its value as it is,
so a patch without a block works unchanged. A control with one goes only to
its paths. `/<patch>/save 1` comes at a mode change and before a restart; it
and `/<patch>/enc/...` cannot be a route (the patch is not started).

## Older patches

Patches written for the old link, a TCP `[netreceive 3000]`, keep working:
when one is loaded, Nebulae writes a converted copy next to it
(`.<name>.osc.pd`, hidden) and starts that one. The original is not changed.
Only that `[netreceive 3000]` is converted; any other `[netreceive]` or
`[netsend]` in the patch stays as it is.

A patch is started unconverted, and gets no values, when the conversion is
not safe: more than one `[netreceive 3000]`, something connected into it, or
its connection-count outlet in use. The log says which.
