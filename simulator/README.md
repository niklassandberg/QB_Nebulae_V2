# Nebulae Sim

Nebulae on the desktop: the front panel on screen, the C++ port of Nebulae
(`Code/nebulae/src`) and the real engines on this computer. The panel takes the
place of nebio's hardware; everything else is the same code as on the Pi.

## Build (Windows, MSYS2 UCRT64)

```
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja git
cmake -S simulator -B <build> -G Ninja
cmake --build <build>
```

JUCE is fetched by CMake. The program is `<build>/NebulaeSim_artefacts/<config>/Nebulae Sim.exe`.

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
`%APPDATA%\NebulaeSim`.
