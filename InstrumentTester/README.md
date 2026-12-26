# Nebulae Instrument Tester

Nebulae on the desktop, to try instruments without a Nebulae: the front panel on screen, the C++ port of Nebulae
(`Code/nebulae/src`) and the real engines on this computer. The panel takes the
place of nebio's hardware; everything else is the same code as on the Pi.

## Build

From the repository's folder:

```
bash InstrumentTester/build.sh
```

It builds into `InstrumentTester/build` (or the folder given after it) and
prints where the program is, e.g.
`InstrumentTester/build/InstrumentTester_artefacts/RelWithDebInfo/Nebulae Instrument Tester.exe`.
The first build downloads JUCE and takes a few minutes; after that only
changed files are compiled. Close the tester before building: Windows does not
let a running program be replaced.

Windows: run it in the "MSYS2 UCRT64" terminal, with

```
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja git
pacman -S mingw-w64-ucrt-x86_64-ccache    # optional: faster builds in new build folders
```

Linux and macOS: cmake, ninja, a C++17 compiler and git (and JUCE's Linux
packages: ALSA, X11, freetype).

## Use

- Knobs: drag up/down or the mouse wheel; double-click = noon.
- Encoders (speed, pitch): the wheel turns, holding the left button presses,
  dragging while held turns it pressed.
- Buttons: held while the mouse is down. The jack above a button is its gate
  input: high while the mouse holds it.
- The white USB slot (or "Audio files") is the folder with the audio files.
- Instrument: a `.scd` or `.pd` (Csound `.instr` later). Load starts its engine
  as Nebulae does: sclang with the repository's `NebInterface` (sclang.exe of
  an installed SuperCollider), or pd.exe.

Command line: `--load <instrument> --audio <folder> --pot <name>=<0..1>`
(`--pot` for start, size, density, overlap, blend, window).

Settings, the generated sclang files and `sim.log` are in
`%APPDATA%\NebulaeInstrumentTester` (an older `NebulaeSim` folder is taken
over).
