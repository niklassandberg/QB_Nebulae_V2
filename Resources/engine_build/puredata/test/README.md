# Pd's audio modes on JACK

`run.sh` runs Pd (patch `adc~ -> dac~`) on a JACK server of its own without a
sound card (`jackd -d dummy`), and `pdbuftest` sends a click through it every
0.1 s: Pd's own delay (minus a direct loop through JACK) and JACK's xruns, per
case. Nebulae's JACK and Pd are not touched; stop Nebulae for quiet results.

    sudo env JACKD_OPTS="-R -P 70" bash run.sh

On the Pi 4 (pd 0.57.0, real time), 2026-12-27, 5 s per case, 0 xruns in all:

| Case | Pd's own delay |
|---|---|
| `-callback`, JACK 64 | 0 frames |
| `-callback`, JACK 32 | silent: "nframes 32 not a multiple of blocksize 64" |
| `-audiobuf 1`, JACK 32 (ring 32, below a block) | silent |
| `-audiobuf 2`, JACK 32 (ring 64) | 128 frames |
| `-audiobuf 3`, JACK 32 (ring 128, Nebulae's automatic) | 192 frames |
| `-audiobuf 10`, JACK 32 (ring 448) | 512 frames |
| `-audiobuf 3`, JACK 64 | 192 frames |
| `-audiobuf 1`, JACK 128 (Pd raises the ring to the period) | 192 frames |
| `-audiobuf 4`, JACK 128 | 256 frames |

Pd's own delay is its ring plus one block (64). The ring is `-audiobuf` in
whole blocks, at least JACK's period; Pd needs one block. Nebulae gives it a
period and a block (`Nebulae::PdAudioBufFor`): one block of room for Pd's
messages, which run in its audio thread.
