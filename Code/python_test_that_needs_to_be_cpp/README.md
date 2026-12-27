# Python test tools (to be ported to C++)

Tools that run on the Nebulae, still in Python while Nebulae itself is C++.
They stay in `Code/` so the firmware has them until they are ported.

| Tool | What it does |
|---|---|
| `hwtest.py` | Hardware test without Nebulae: audio plays, every input shown live, LEDs follow. `create_fw_update.sh --hwtest` makes a firmware that runs it at boot (`startup.sh`). |
| `ledwalk.py` | Lights each LED alone, one after another: dead LEDs, swapped colours. |
| `nebio.py` | The Python link to the nebio C++ library, for the tools here. |
| `nebmixer.py` | The sound card's mixer (input gain), for the tools here. |
| `boot_time.py` | How long the last start took, from power-on to sound. |

The noise measurement tools (`noise_measure.py`, `noise_parts.py`,
`noise_test_load.py` and the scripts that use them) are in `measurements/noise/`;
`noise_test_load.py` uses `nebio.py` from here.
