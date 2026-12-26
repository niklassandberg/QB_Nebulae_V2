# Python test tools (to be ported to C++)

Tools that run on the Nebulae, still in Python while Nebulae itself is C++.
They stay in `Code/` so the firmware has them until they are ported.

| Tool | What it does |
|---|---|
| `hwtest.py` | Hardware test without Nebulae: audio plays, every input shown live, LEDs follow. `create_fw_update.sh --hwtest` makes a firmware that runs it at boot (`startup.sh`). |
| `ledwalk.py` | Lights each LED alone, one after another: dead LEDs, swapped colours. |
| `nebio.py` | The Python link to the nebio C++ library, for the tools here. |
| `nebmixer.py` | The sound card's mixer (input gain), for the tools here. |
| `noise_measure.py` | Noise at the audio input (cable from output to input), for `Code/scripts/noise_test.sh`. |
| `noise_parts.py` | Noise of each part of the Pi, one at a time (A B A B A recordings). |
| `noise_test_load.py` | The load of a running Nebulae without Nebulae, for `noise_test.sh`. |
| `noise_compare_analyze.py` | On the PC: compares `noise_compare.sh` results of two firmwares. |
| `boot_time.py` | How long the last start took, from power-on to sound. |
