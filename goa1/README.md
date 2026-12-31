# GOA-1

A Goa trance groovebox firmware for the M-VAVE FM-1. Press PLAY and a full Goa groove runs: a punchy kick, the
rolling 16th bassline between the kicks, hats with an open off-beat and a clap, and a 303-style acid line with
accent, slide and a ping-pong delay, with percussion and a plucked lead on top. Every part has its own 16 steps to edit,
and MIDI goes over USB and Bluetooth. You play it live from the panel with filter sweeps, mutes, a riser, delay throws
and key changes.

Built on [fm1-base](https://github.com/charlesvestal/fm1-base), which runs on
[felucca-bsp](https://github.com/hugelton/felucca-bsp). MPL-2.0.

> **Status: early.** GOA-1 passes its tests in fm1-base's host simulator, where the sound and screen were checked. It
> has had little testing on real units so far. Read [Before you install](#before-you-install) and
> [Going back to the stock firmware](#going-back-to-the-stock-firmware) first.

## Controls

| Control | What it does |
| --- | --- |
| **PLAY** | Start / stop (green LED blinks on the beat) |
| **FX / SEL / ENV / LFO** | KICK / BASS / HATS / ACID on or off (lit = playing) |
| **GLO + ENV / LFO** | PERC / LEAD on or off |
| **SEQ** | A new acid line (generated in the groove's scale) |
| **ARP** | Mutate: changes 2 or 3 steps of the line |
| **REC** (hold) | BUILD: a noise riser, and the acid opens up over about 8 s. Let go for the drop |
| **GLO** (hold) | THROW: the acid goes fully into the delay, with long feedback |
| **Keys** | Set the root note. The whole groove moves to it (the root's keys glow) |
| **OCT- / OCT+** | Acid octave (-1, 0, +1) |
| **ALGO** | Tempo, 100–180 BPM |
| **PRESET** | Groove 1–16. While playing, the switch happens at the next bar |
| **GLO + PRESET** | Screen colour theme |
| **GLO + HOME** | Bluetooth on or off (remembered) |
| **SELECT** | Page: ACID, TONE, SPACE, LEAD, MIX, GROOVE. In EDIT: the part |
| **K1–K4** | The four controls of the page (below) |
| **SAVE** | Store the groove in its slot (lit when there are unsaved changes) |
| **EDIT** | The step sequencer (below) |
| **HOME** | Back to the ACID page, and out of EDIT |
| **MASTER** | Volume |

| Page | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| ACID | Cutoff | Resonance | Env mod | Decay |
| TONE | Accent | Drive | Slide time | Wave (saw / square) |
| SPACE | Delay level | Feedback | Delay time (1/16, 1/8, 3/16, 1/4) | Psy LFO (slow cutoff sweep over 2 bars) |
| LEAD | Lead level | Bright (the filter) | Decay | Perc level |
| MIX | Kick | Bass | Hats | Acid |
| GROOVE | Scale | Length (4–16: the acid loops against the drums' 16) | Bass style (ROLL, GALLOP, OFFBEAT, or SEQ: its own steps) | Wild (how far new lines wander) |

Scales: Phrygian, Phrygian dominant, harmonic minor, Hungarian minor, double harmonic, natural minor. A line is stored
as scale degrees, so changing the scale re-colours the same line.

### The step sequencer (EDIT)

Each part has 16 steps. Press **EDIT**, then turn **SELECT** to pick the part: KICK, BASS, HATS, PERC, ACID or LEAD.

| Control | ACID, LEAD | KICK, BASS, HATS, PERC |
| --- | --- | --- |
| **K1** | Step | Step |
| **K2** | Note | Sound (below) |
| **K3** | Accent on / off | Accent on / off |
| **K4** | Slide on / off | – |
| **Keys** | Write the note and go to the next step | The 16 white keys are the 16 steps: on / off |
| **REC** (tap) | Rest / note | Step on / off |
| **SEQ / ARP** | New line / mutate it | New pattern / mutate it |

| Part | Sounds |
| --- | --- |
| BASS | ROOT, 2ND, 5TH, OCT (in the groove's scale) |
| HATS | CLOSED, OPEN, CLAP, CL+CP (closed and clap) |
| PERC | LOW, MID, HIGH, ZAP |

The bass follows its style (GROOVE page) until you change one of its steps. It then switches to SEQ and plays its own
steps, starting from the style's. If you go back to a style and change a step there, that style's steps replace yours. SAVE stores all of it with the groove.

### MIDI over USB and Bluetooth

GOA-1 sends MIDI clock, start / stop, the acid's notes on channel 1 and the lead's on channel 2, so you can record the
lines or sync a DAW to the FM-1. Received start / stop runs the transport, and a received note sets the root.

Bluetooth is Bluetooth MIDI with a computer, phone or tablet, not audio to headphones or speakers. It is on by default:
connect from the other side's Bluetooth MIDI settings or music app. **BT** under the pattern is grey while it waits and
lit while connected. GLO + HOME turns it off.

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

Every build identifies as `FM-1_6041`. Builds from before that change identified as `FM-1_4700`; the V15 round-trip test
on a real FM-1 was done with one of those.

## Releases

GitHub builds the releases from this repository and signs them, with The Firmware Hub's shared workflow
([fm1-build](https://github.com/zvenson/fm1-build), called by `.github/workflows/release.yml`). A version tag starts it:

    git tag v1.2 && git push origin v1.2

It runs `goa1/release.sh` and `goa1/tests/run.sh`; when a test fails, there is no release. Don't replace the package by
hand afterwards: its signature would no longer fit. Anyone can check a package (0.1 was built by hand and is not signed):

    gh attestation verify goa1-1.2.fwsc --repo fabianv78/goa1 \
      --signer-workflow zvenson/fm1-build/.github/workflows/build.yml

## Before you install

Early reports on the FM-1 say a bad flash can leave a unit that needs recovery, so go step by step:

1. Update the FM-1 to M-VAVE's stock **V15** firmware first, if it runs something older.
2. Have M-VAVE's own firmware package (`.fwsc`) saved on your computer **before** you install GOA-1. It is what takes
   you back, and what finishes an update that was cut off.
3. Install GOA-1 (needs `pip install mido python-rtmidi`):

        python3 tools/fm1_install.py goa1/build/goa1.fwsc

4. On first boot, check the screen: the pattern and the CPU readout should be visible, and PLAY should start the
   groove. If starts keep failing, fm1-base's boot guard steps in: safe mode after 2 failed starts, the chip's
   update mode after 4, so you can install something else.

### Updating from 0.1

Your saved grooves are kept and sound the same: LEAD and PERC are there but off (GLO + LFO, GLO + ENV). Once a groove is
saved, or Bluetooth is switched on or off, the bank is in the new format. GOA-1 0.1 can't read that and would start with
the factory grooves again.

## Going back to the stock firmware

An update runs in two steps, and the FM-1 restarts between them:

1. GOA-1 checks the package and starts the update loader that comes with it. The screen shows UPDATE.
2. The loader writes the firmware. With M-VAVE's package this is **M-VAVE's loader: the screen is black**, and the FM-1
   shows up on USB under another name ("USB Composite Device").

**A black screen in step 2 is normal. Do not unplug the FM-1 or close the installer until it says it is done.** Use a
data cable straight into the computer, and close other programs and browser tabs that use MIDI. Then:

    python3 tools/fm1_install.py FM-1.fwsc        # M-VAVE's package, whatever its file is called

### If it was cut off: black screen, and it stays black

The FM-1 is most likely not broken. It waits in the update loader, also after switching it off and on, until an
installer finishes the write. Plug it in and ask it:

    python3 tools/fm1_install.py --info

If it answers `ota-FM-1_015  [update loader (update not finished)]`, run the install again **with the same M-VAVE
package**. The `015` is not a reliable sign of the package's version: firmwares built like GOA-1 give the loader that
name whichever package they start. Do not install GOA-1 or another firmware at this point; `fm1_install.py` refuses it.

`fm1_rescue` and M-Flasher don't find an FM-1 in this state. They look for the chip's own download mode (USB
`4c4a:8057`), and the update loader is `4d4a:4155`.

## Files

| File | What |
| --- | --- |
| `dsp/goa_dsp.c`, `dsp/goa_dsp.h` | The sound engine: acid voice, lead, kick, bass, hats, clap, percussion, riser, delay, clock, pattern generator |
| `app.c`, `app.h` | Panel, screen, LEDs, MIDI, the bank of 16 grooves (saved to flash) |
| `fm1.toml` | Build settings (fixed identity `FM-1_6041` for all builds) |
| `words.tsv` | Words for fm1-base's screen reader |
| `tests/*.txt` | Host simulator scripts |

## Licence

MPL-2.0, like fm1-base and felucca-bsp.
