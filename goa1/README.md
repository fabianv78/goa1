# GOA-1

A Goa trance groovebox firmware for the M-VAVE FM-1. Press PLAY and a full Goa groove runs: a punchy kick, the
rolling 16th bassline between the kicks, hats with an open off-beat and a clap, and a 303-style acid line with
accent, slide and a ping-pong delay. You play it live from the panel with filter sweeps, mutes, a riser, delay throws
and key changes.

Built on [fm1-base](https://github.com/charlesvestal/fm1-base), which runs on
[felucca-bsp](https://github.com/hugelton/felucca-bsp). MPL-2.0.

> **Status: untested on hardware.** GOA-1 builds and passes its tests in fm1-base's host simulator, where the sound
> and screen were checked. It has **not** been compiled with the JieLi toolchain or run on an FM-1 yet. See
> [Before you install](#before-you-install).

## Controls

| Control | What it does |
| --- | --- |
| **PLAY** | Start / stop (green LED blinks on the beat) |
| **FX / SEL / ENV / LFO** | KICK / BASS / HATS / ACID on or off (lit = playing) |
| **SEQ** | A new acid line (generated in the groove's scale) |
| **ARP** | Mutate: changes 2 or 3 steps of the line |
| **REC** (hold) | BUILD: a noise riser, and the acid opens up over about 8 s. Let go for the drop |
| **GLO** (hold) | THROW: the acid goes fully into the delay, with long feedback |
| **Keys** | Set the root note. The whole groove moves to it (the root's keys glow) |
| **OCT- / OCT+** | Acid octave (-1, 0, +1) |
| **ALGO** | Tempo, 100–180 BPM |
| **PRESET** | Groove 1–16. While playing, the switch happens at the next bar |
| **GLO + PRESET** | Screen colour theme |
| **SELECT** | Page: ACID, TONE, SPACE, MIX, GROOVE |
| **K1–K4** | The four controls of the page (below) |
| **SAVE** | Store the groove in its slot (lit when there are unsaved changes) |
| **EDIT** | Step edit (below) |
| **HOME** | Back to the ACID page, and out of EDIT |
| **MASTER** | Volume |

| Page | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| ACID | Cutoff | Resonance | Env mod | Decay |
| TONE | Accent | Drive | Slide time | Wave (saw / square) |
| SPACE | Delay level | Feedback | Delay time (1/16, 1/8, 3/16, 1/4) | Psy LFO (slow cutoff sweep over 2 bars) |
| MIX | Kick | Bass | Hats | Acid |
| GROOVE | Scale | Length (4–16: the acid loops against the drums' 16) | Bass style (ROLL, GALLOP, OFFBEAT) | Wild (how far new lines wander) |

Scales: Phrygian, Phrygian dominant, harmonic minor, Hungarian minor, double harmonic, natural minor. A line is stored
as scale degrees, so changing the scale re-colours the same line.

**Step edit (EDIT):** K1 picks the step, K2 changes its note, K3 turns accent on or off, K4 turns slide on or off.
Playing a key writes that note into the step and moves to the next one. A tap on REC turns the step into a rest, or
back into a note.

**MIDI (USB):** sends MIDI clock, start / stop, and the acid's notes on channel 1, so you can record the line or sync a
DAW to the FM-1. Received start / stop runs the transport, and a received note sets the root.

The screen shows **CPU n%** under the pattern: the audio load. If it ever shows **X** followed by a number, the audio
had dropouts. Please report it.

## Build

GOA-1 is an app folder for fm1-base. Put it inside an fm1-base checkout:

    git clone --recursive https://github.com/charlesvestal/fm1-base
    cp -r goa1 fm1-base/
    cd fm1-base

Try it on your computer first. No toolchain is needed for this step, only a C compiler and Python 3 with Pillow:

    tools/build.py goa1 --host
    goa1/build/host/goa1_host goa1/tests/basic.txt goa1/build/host     # checks; writes screenshots and a WAV
    goa1/build/host/goa1_host goa1/tests/demo.txt goa1/build/host      # a 45 s demo: goa1/build/host/demo.wav
    tools/build.py goa1 --web                                          # browser emulator (needs Emscripten)

For the FM-1 itself you need JieLi's Linux toolchain and three files of the AC79 SDK (fm1-base's README explains
both, and on macOS the toolchain runs in Docker or podman):

    tools/get_toolchain.sh
    tools/build.py goa1                       # -> goa1/build/goa1.fwsc

## Before you install

Early reports on the FM-1 say a bad flash can leave a unit that needs recovery, so go step by step:

1. Update the FM-1 to M-VAVE's stock **V15** firmware first, if it runs something older.
2. Do a test run of the install path with felucca-bsp's safe `hwtest` firmware, or with fm1-base's `template`. Make
   sure you can get back to stock with felucca-bsp's `tools/fm1_rescue.sh` (macOS) before trying new code.
3. Install GOA-1 (needs `pip install mido python-rtmidi`):

        python3 tools/fm1_install.py goa1/build/goa1.fwsc

4. On first boot, check the screen: the pattern and the CPU readout should be visible, and PLAY should start the
   groove. If starts keep failing, fm1-base's boot guard steps in: safe mode after 2 failed starts, the chip's
   update mode after 4, so you can install something else.

## Files

| File | What |
| --- | --- |
| `dsp/goa_dsp.c`, `dsp/goa_dsp.h` | The sound engine: acid voice, kick, bass, hats, clap, riser, delay, clock, pattern generator |
| `app.c`, `app.h` | Panel, screen, LEDs, MIDI, the bank of 16 grooves (saved to flash) |
| `fm1.toml` | Build settings (`id_prefix` FM-1_47: change it if it clashes with another firmware) |
| `words.tsv` | Words for fm1-base's screen reader |
| `tests/basic.txt`, `tests/demo.txt` | Host simulator scripts |

## Licence

MPL-2.0, like fm1-base and felucca-bsp.
