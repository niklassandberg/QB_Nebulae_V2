# Programs/common

`neb_audio.h`: a program's audio, header only, what our programs use. Through
JACK (with the own buffer below) or straight on the card (`--alsa <device> -r
<rate>`, as Nebulae starts a program with `alsa,on` outside live mode: a period
of `-Z` frames, else `-z`, else 128, three periods as the card's buffer, a
thread of its own at real-time priority 49). `Open()` takes `-z`, `-Z`,
`--alsa` and `-r` out of argv, connects to the card's ports on JACK and sends
`/neb/prog/ready` after the first cycle, both ways. Link it with JACK and ALSA
(`pkg_check_modules(... alsa)`).

    neb::Audio audio;
    if (!audio.Open(argc, argv, "audrey", 1, 2, process)) return 1;   // after the OSC server
    while (!quit && audio.Running()) { usleep(100000); audio.Poll(); }
    audio.Close();

`Open()`'s last argument (optional): a function of the sample rate, called
before the first audio (TheLaboratory allocates its buffer there).
`SetConnect(false)` before it: JACK's ports left unconnected (`--no-connect`).

`neb_jack_buffer.h`: a program's own buffer on JACK (`-z`, `-Z`), header only,
the same design as scsynth's in the Nebulae's SuperCollider package. Without
`-Z` (or `-Z` at most JACK's period) the program computes in JACK's callback as
before; with `-Z` larger, a thread of its own (one priority below JACK's)
computes `-Z` frames at a time, in pieces of at most `-z`. Latency: 2 x `-Z`
frames. A chunk not ready in time plays as silence and is reported ("own
buffer too small", at most every 5 s). A new JACK period starts it again.

    neb::BufferArgs args = neb::TakeBufferArgs(argc, argv);   // first in main()
    buffer.Attach(client, {in}, {out_l, out_r}, args, process, "audrey");
    jack_activate(client);
    while (!quit) { usleep(100000); buffer.Poll(); }

`process(in, out, frames)` replaces the JACK process callback: `in[ch]` and
`out[ch]` hold `frames` samples. A program's CMakeLists adds
`target_include_directories(<target> PRIVATE ../../common)`.

Ready: once a JACK cycle has run the program, the next `Poll()` sends
`/neb/prog/ready` (OSC) to Nebulae's nebio on 127.0.0.1:3011; Nebulae waits
for it after the program's port (at most 2 s, then the port counts as ready).
A program gets this with the header, nothing of its own.

## Test (`test/`)

`test/run.sh` runs proxy and `test/spikeprog.cc` (in -> out, a busy-wait of
`--spike-ms` every `--every-ms`) on a JACK server of its own without a sound
card, with the click delay measured by
`Resources/engine_build/puredata/test/pdbuftest.cpp`.

    sudo env JACKD_OPTS="-R -P 70" bash test/run.sh

On the Pi 4, real time, 2026-12-27, 5 s per case:

| Case | Result |
|---|---|
| proxy, no `-Z` | own delay 0, 0 xruns |
| proxy `-Z 512` (JACK 64), `-Z 256 -z 64` (JACK 32) | 1024, 512 frames; real time thread |
| `-Z 96` at JACK 64 | not a multiple: no own buffer, 0 |
| 2 ms spike every 200 ms, JACK 32, no `-Z` | 60 xruns |
| the same, `-Z 256` | 0 xruns |
| the same, `-Z 64` (shorter than the spike) | 0 xruns, late periods reported |
| `-z 16 -Z 256` | process() gets at most 16 frames |
| JACK 64 -> 128 while `-Z 512` runs | starts again, 1024 |
| audrey (built on the Pi), JACK 32, without and with `-Z 256` | 0 xruns; "own buffer of 256 frames" |
