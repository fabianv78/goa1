# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

GOA-1, a Goa trance groovebox firmware for the M-VAVE FM-1, living inside a copy of
[fm1-base](https://github.com/charlesvestal/fm1-base). The app is `goa1/`; nearly everything else is the upstream
platform (its `README.md`, `DESIGN.md`, `template/`, `examples/`, `tests/`). Prefer solving app problems in `goa1/`
and leaving platform files alone.

`bsp/` is a git submodule (felucca-bsp: chip, board, update loader, packaging). If it is empty, run
`git submodule update --init`.

## Commands

Run from the repository root. The build needs Python 3.11+ with Pillow: use any such `python3`, or the pinned `.venv`
(`uv sync --frozen`, or `tools/setup_toolchain.sh --only python`) and call `.venv/bin/python tools/build.py ...`.

    tools/build.py goa1 --host       # host simulator (only needs cc): goa1/build/host/goa1_host
    goa1/build/host/goa1_host goa1/tests/basic.txt goa1/build/host   # GOA-1's checks; writes PNGs and a WAV
    goa1/build/host/goa1_host goa1/tests/demo.txt goa1/build/host    # 45 s demo, demo.wav
    tools/build.py goa1 --web        # browser emulator (needs emcc)
    tools/build.py goa1              # firmware package goa1/build/goa1.fwsc (needs JieLi toolchain + AC79 SDK files)

- Firmware toolchain: `tools/setup_toolchain.sh` puts pinned copies in `.toolchain/`, which `build.py` finds by itself;
  otherwise set `JIELI_TOOLCHAIN` and `AC79_SDK`. On macOS it runs in Docker/podman.
- `--release X.Y` refuses until `fm1.toml` has the `firmware.json` keys (`author`, `install`, `repo`, `screenshot`; see
  `docs/FIRMWARE-JSON.md`).
- On a device (needs `mido` and `python-rtmidi`: `uv sync --group device`): `tools/fm1_install.py goa1/build/goa1.fwsc`
  installs; `tools/fm1_remote.py listen tap REC wait 3000 screen log` drives the panel and reads the screen back.

### Tests

- **App:** a simulator script is a single test; it exits 1 when an `expect` fails. The script commands are documented at
  the top of `host/plat_host.c`. App-specific `expect` names come from `app_expect` at the end of `goa1/app.c`.
- **Platform:** `tests/run_tests.sh` runs everything, and only matters when platform files change. Build the template
  first (`tools/build.py template --no-ble`; needs the toolchain). It also uses Node, and `UPKR` for the boot decoder
  tests; `.github/workflows/host-tests.yml` has the full setup. There is no filter option: to run one test, copy its
  `run NAME ...` command from the script. Logs go to `template/build/tests/NAME.log`.

There is no separate linter: the firmware build runs its own checks (below).

## Architecture

    goa1/ (app.c, dsp/)  ->  include/plat.h  ->  device/ (FM-1)  or  host/plat_host.c (simulator, browser)  ->  bsp/

The app sees only `plat.h`, so the same code runs on the FM-1, in the simulator and in the browser. `app.h` is the
app's half of the contract: configuration macros, the store map, and the callbacks the platform calls.

- **Unity build:** `device/unity.c` (or `host/plat_host.c`) includes the platform and then `app.c` as one compilation
  unit at -Os, so `app.c` uses `gfx.c` and `announce.c` functions directly. Files listed under `o2` in `fm1.toml`
  (`dsp/goa_dsp.c`) are compiled separately at -O2; new DSP files must be added there.
- **`fm1.toml`** selects optional platform parts (Bluetooth, WiFi, second core, USB audio...).
  GOA-1 has Bluetooth MIDI on fm1-base's own stack (`ble_stack = "own"`). The keys are documented
  in the docstring of `tools/build.py`, the parts in `README.md`'s "Optional parts" table.
- **Contexts:** `app_render` runs in the audio interrupt (256-frame blocks), and also drains MIDI in, handing notes and
  transport to the UI through volatile flags. `app_frame` (about 60 Hz) and `app_input_only` run in the main loop.

### GOA-1's data flow

- `cur` (`scene_t`) is the groove being edited and `bank` is what is saved; `dirty` says they differ. `apply()` copies
  `cur` into the global `goa` (`goa_t`), the engine's parameters: the UI writes them as single stores and the render
  reads them once a block. The patterns are copied under `plat_lock` with `goa_set_patterns`.
- Parts are `TR_*` (saved as bits: add at the end). ACID and LEAD are lines of notes (`goa_step_t`); KICK, BASS, HATS and
  PERC are lanes of bytes (`LN_*`, `DS_*`). The bass plays its style's steps unless the style is `BASS_SEQ`.
- Controls are table-driven: a new one needs an entry in the `C_*` enum, `CTL`, a page in `PAGE_CTL`, `apply()`, and a
  default in `scene_factory`.
- The bank is stored raw as `OBJ_BANK`. Changing the size of `scene_t` or `NCTL` makes `bank_load` discard users' saved
  grooves for the factory ones unless it converts them, as `bank_from_v1` does for 0.1's bank ("GOA1"); any layout
  change needs a new `BANK_MAGIC`. Loaded values are clamped in
  `scene_check`.
- The screen is redrawn in bands (`ui.r_head`, `r_pat`, `r_trk`, `r_page`): set the flag rather than drawing directly.
- New on-screen abbreviations need a spoken form in `goa1/words.tsv` for the screen reader.

## Constraints

The firmware build enforces these, but `--host` does not, so passing in the simulator is not enough:

- No `double`: the FPU is single precision. Use `f` suffixes and `lib`/`include` fast maths (`fastmath.h`).
- No hardware access outside `bsp/`: no register addresses, volatile pointer casts or inline asm in the app, `device/`
  or `include/`.
- Default memory limits: 581 KB app slot in flash, 96 KB RAM for `.data` + `.bss`, 336 KB pool for big buffers.

Licensing: fm1-base files are MPL-2.0; don't bring in GPL code (`link/`, Ableton Link, is the one GPL-3.0-only part and
is off here). See `LICENSING.md`.

`build/` is in `.gitignore`, but `goa1/build/` was committed, so builds show up as changes in `git status`.
Every GOA-1 build identifies as `FM-1_6041` (`fixed_id` in `goa1/fm1.toml`); builds before that were `FM-1_4700`. One of
those was tested on one FM-1 (2026-12-22): installed over stock V15, played, and put back to V15 with
`tools/fm1_install.py`. The 0.1 release package (`goa1-0.1.fwsc`, `FM-1_6041`) was installed over that build the same day;
it plays and keeps saved grooves. The committed `goa1.fwsc` is a newer dev build (sequencer, LEAD, PERC,
Bluetooth MIDI), installed over 0.1 on the same FM-1 on 2026-12-31: at most 33 % CPU, no dropouts in short runs, MIDI
both ways over Bluetooth with a Linux computer.
