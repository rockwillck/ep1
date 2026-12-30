# EP1 OS
EP1 OS is a drop-in firmware replacement for the ELZ_1 Play.

It changes the ELZ_1 Play from an experimental synthesizer to a more conventional groovebox or idea machine. EP1 OS features a four-track tape-style looper, an endless sequencer, a sample editor & drum slicer, a three-layer synthesizer, a physically-modeled string instrument, a wavetable engine (stock + Serum `.wav`), a velocity-layered SD/SFZ multisampler, an 8-engine Synth Lab (Open-XY/Braids), an expanded stereo modulation FX bus, and an additive global chord & arpeggiator (`TONE > CHD`).

A full manual and set of all views is available on the [site](https://ep1.choi.kim).

> **Download:** [**EP1 OS Beta Release (`ELZ_1.play.zip`)**](https://github.com/rockwillck/ep1/releases) · **Support:** [**Buy Me a Coffee**](https://buymeacoffee.com/williamck)

![EP1 OS Views](site/ep1-views-grid.png)

## Install

EP1 OS flashes onto a Sonicware ELZ_1 Play using its built-in update mode. It only replaces the main system image and leaves the factory bootloader (`bmtd`) and stock preset flash (`pmtd`) untouched, so you can always go back to stock firmware.

### Flashing to hardware

1. Download and unzip `ELZ_1.play.zip` from the [**Beta release**](https://github.com/rockwillck/ep1/releases), format an SD card as `FAT32`, and copy `ELZ_1 play.bin` to the root folder. Keep a backup of Sonicware's stock `ELZ_1 play.bin` somewhere safe.
2. With the ELZ_1 Play powered off, insert the SD card and connect the AC adapter (or use fresh AA batteries—don't lose power while flashing).
3. Hold **1 (SYNTH)** and press **POWER** to open Boot Mode.
4. Select **SYSTEM UPDATE**, press **OK**, then press **OK** again to confirm.
5. Wait until the screen says **Please restart**, then power the unit off and back on.

| Task | How |
| --- | --- |
| **Normal boot** | Press **POWER**. Boots straight from internal flash (no SD card needed to boot; keep a FAT32 SD card in to save projects, patches, samples, WAV exports, and stock wavetables). |
| **Test a build from SD** | Put `ELZBOOT.BIN` at the root of the SD card and hold **FN** while powering on. Runs the SD build without touching internal flash. |
| **Hardware diagnostic** | Hold **FN** at power-on with no `ELZBOOT.BIN` on the SD card. |
| **Return to stock** | Put Sonicware's official `ELZ_1 play.bin` on the SD card, hold **1 (SYNTH) + POWER**, select **SYSTEM UPDATE**, press **OK** twice, and restart when prompted. |

### Stock wavetables (optional)

EP1 OS doesn't bundle Sonicware's proprietary wavetable ROMs—out of the box, the **WAVE** engine uses 16 built-in synthesized wavetables. To unlock all 40 official ELZ_1 Play wavetables (the 24 Sonicware tables `01 TRI-PHASE`–`24 RANDOM` and the 16 Waldorf tables `25 RESONT 2`–`40 ANOTHERWT`), load them straight from Sonicware's own update files on your SD card:

1. Go to the [**Sonicware Downloads page**](https://sonicware.jp/pages/downloads) (under **ELZ_1 play**) and download [**Ver.2.0.109**](https://www.sonicware.co.jp/DL/ELZ_1_play/Firmware/ELZ_1_play_v2_0_109.zip)—this single zip contains both files.
2. Unzip it and copy `ELZ_1 play Contents.bin` to the root of your SD card. (If your SD card already has a stock ELZ_1 play library at `ELZ_1 play/WaveTableData/PresetWaveTable.bin`, EP1 OS loads that automatically too.) This adds the 24 Sonicware wavetables (`TRI-PHASE`, `FORMANT`, `EP VINTAGE`, `FM+FOLD`, etc.).
3. Rename Sonicware's `ELZ_1 play.bin` from that zip (or from [**Ver.3.1.149**](https://www.sonicware.co.jp/DL/ELZ_1_play/Firmware/ELZ_1_play_V3_1_149.zip)) to `STOCK.BIN` so it doesn't overwrite EP1 OS's `ELZ_1 play.bin`, and copy `STOCK.BIN` to the root of your SD card. This adds the 16 Waldorf wavetables.
4. Insert the SD card and power on. The first boot indexes `Contents.bin` (about 6–8 seconds with a progress bar) and writes a small cache (`ELZWT24.BIN`) on the card so later boots stay fast.

You can use either file on its own (24 or 16 tables), both together (all 40), or neither (16 built-in fallbacks). Removing `ELZ_1 play Contents.bin` automatically ignores the cache.

### Serum wavetables (optional)

Like the stock ELZ_1 Play firmware—without its 100-table cap—EP1 OS imports up to 472 custom Xfer Serum (and WaveEdit/Vital) `.wav` wavetables alongside all 40 stock tables (512 total).

1. In Xfer Serum's Wavetable Editor, pick **Export → Export All as 32-bit (.wav)** (16-bit, 24-bit, and 32-bit PCM or float, mono or stereo, 1–256 frames, with or without Serum's `clm` chunk are all supported).
2. Copy your `.wav` files into your stock `ELZ_1 play/WaveTableData/` folder, or create a `WaveTableData` folder at the root of your SD card (`WAVETABLES` and `WT` also work). Up to two levels of subfolders (e.g. `ELZ_1 play/WaveTableData/Serum/Analog/`) are scanned automatically.
3. Power on. New or changed files are indexed once into `ELZWTU.BIN` so later boots stay fast. Hold **FN + A** on **WAVE** (or **WT MORPH**) to jump directly between banks (Sonicware / Waldorf / User Serum, and ±16 inside User).

### SD / SFZ & live multisamples

The **MLT** engine includes 3 built-in velocity-layered studio instruments (`VINTAGE EP`, `TAPE TRON`, and `VEL GRAND`), streams up to 21 user SD/SFZ folders directly from the SD card in native stereo (keeping only a ~250 ms attack pre-buffer per zone in RAM so instrument switching is near-instant and SD libraries aren't limited by the 16 MiB RAM pool), and lets you sample new velocity-layered instruments right on the unit:

1. **Sample on the unit:** Switch to **MLT** and turn **A** past your saved multis to `EMPTY` (or edit any existing instrument). Play a note and press **FN + X** to split a zone across the keyboard (splits to the direct left of the note if it's in the top 50% of the keyboard, and to its direct right if in the bottom 50%), and press **Y** to set `1Z` / `2Z` / `3Z` / `4Z` velocity layers on that column. Tap **FN** after playing a key to toggle that zone ON/OFF for recording (you can arm multiple zones at once), then press **OK** to record into all toggled zones simultaneously (from USB/Aux/Mic or Tape via **X**; if none are toggled, **OK** auto-arms the zone under the note cursor and records into it—recording never auto-splits), and press **OK** again to stop. Your work auto-saves temporarily into `LIVE DRAFT` so bumping **A** or **TYPE** won't lose it. Turn **D** (`CUT`) to move the highlighted zone's bottom cutoff (raising the bottom zone creates silence below it), press **CLR** to delete the active highlighted zone (**FN + CLR** clears all zones), and **SAVE** to name and write a permanent `INSTR.SFZ` + `.WAV` folder onto the SD card.
2. **Or stream from SD:** Create a `MultiSamples` folder at the root of your SD card (`MULTISAMPLE` and `MS` also work) with one subfolder per instrument, e.g. `MultiSamples/RhodesMk1/`.
3. Drop an `.sfz` file alongside its mono or stereo 16/24/32-bit `.wav` files (or inside a `Samples/` subfolder). Supports `<group>`/`<region>` opcodes (`sample`, `pitch_keycenter`, `lokey`/`hikey`, `lovel`/`hivel`, `loop_mode`, `loop_start`/`loop_end`, `tune`, `volume`). Or drop loose note/velocity-named `.wav` files (like `Rhodes_C3_soft.wav`, `Rhodes_C3_hard.wav`) and EP1 OS auto-maps keys and velocity layers automatically.
4. Select instruments with **A** on **MLT** (**FN + A** jumps between Built-in and SD banks). Stereo WAVs stay full stereo all the way through dual filters, envelopes, LFO, and stereo FX.

### Building from source

Firmware builds require TI C6000 CGT 8.5.0.LTS under `toolchains/ti-cgt-c6000/ti-cgt-c6000_8.5.0.LTS` and a copy of `ELZ_1_play_V3_1_149.zip` in the repo root (used as the update container carrier).

```bash
# Build firmware (build/firmware/ELZBOOT.BIN + build/firmware/ELZ_1 play.bin)
python platform/elz1play/firmware/build_firmware.py
python platform/elz1play/firmware/build_internal_flash.py

# Build Windows desktop simulator (MSYS2 UCRT64 g++)
python platform/desktop/build_sim.py
```

## Manual

### Basics

Colors match the knobs: cyan moves with **A**, orange with **B**, pink with **C**, and violet with **D**. All five encoders are infinite and relative, so switching engines or tabs never causes values to jump.

| Control | What it does |
| --- | --- |
| **1 – 7** | Jump to Engine, Shape/Layer, Motion, Filter, Setup, Project, or Tone/FX. The active button lights up. |
| **LOOP / PTN / MEM** | Jump to the 4-track Tape recorder, Endless Sequencer, or Patch/Sample/RAM browser. |
| **TYPE** or **+ / -** | Switches engines or sub-tabs on sound screens. On Tape, **TYPE** scrubs the playhead. |
| **FN + any knob** | Fine adjustment (quarter-size steps), or reaches secondary parameters shown on screen. The **FN** button lights up on views that have `FN` shortcuts. |
| **OCT - / OCT +** | Shifts the keyboard from `-2` to `+2` octaves. LED colors: cyan (`-1`), blue (`-2`), yellow (`+1`), red (`+2`). |
| **METRO** | Opens the Metronome popup. **TYPE** click on/off, **A** BPM, **B** count-in beats, **C** snap on/off, **D** volume. **PLAY** also toggles the click while open. |
| **SAVE** | Saves whatever you're working on to SD: the project on Tape/Project/Sequencer, a sample on **MEM > SMP** (or **FN + SAVE** on Sampler/Drum), or the active patch everywhere else. |
| **Hold POWER** | Mutes audio, auto-saves your project, tape, pattern, patch, settings, and live sample to SD, then powers off. |

### Sound

Each of the seven engines (`SYN`, `STR`, `SMP`, `DRM`, `WT`, `MLT`, `LAB`) keeps its own patch, EQ, delay, reverb, and modulation FX settings. Turn **TYPE** (or tap **+ / -**) on any view to step through its tabs.

| View | Button | A (Cyan) | B (Orange) | C (Pink) | D (Violet) |
| --- | --- | --- | --- | --- | --- |
| **ENGINE · SYNTH** | `1` | Layer A level | Layer B level | Layer C level | Drift (cylinder → torus) |
| **ENGINE · STR** | `1` / `2` | Pluck to Bow | Damping | Body resonance | Brightness / tone |
| **ENGINE · SMP** | `1` | Sample start | Sample end | Tune | Loop on/off |
| **ENGINE · DRM** | `1` | Slice start | Slice end | Slice pitch | Slice gain |
| **ENGINE · WAVE** | `1` | Wavetable 01–512 (**FN+A** bank jump) | Morph position | Stereo unison detune | Sub oscillator (-1 oct) |
| **ENGINE · MLT** | `1` | Instrument 01–26 (`LIVE DRAFT` + `EMPTY` at end; **FN+A** Built-in/SD) | Velocity layer bias | Tape drift & warmth | Zone bottom cutoff (`0–127`, silence below bottom zone) |
| **ENGINE · LAB** | `1` | Special Synth 01–08 (Braids CSW/Fold, 2/4-Op FM, Chord, Super Drone, Grains, MNMD Perc) | Harmonics / Ratio / Chord | Timbre / Fold / Index / Pos | Morph / Feedback / Swarm / Spray |
| **SHAPE · LAYER** | `2` (SYNTH) | Wave shape | Octave (**FN+B** semi) | Detune | Pulse / morph |
| **SHAPE · SMP MODE** | `2` (SMP) | Start | End | FWD / REV | WARP (**FN+D** loop) |
| **SHAPE · SLICE** | `2` (DRM) | Slice start | Slice end | Slice pitch | Slice gain |
| **SHAPE · WT MORPH** | `2` (WAVE) | Table B (**TYPE** / **+ -**) | Table B morph pos | Table A ↔ B blend mix | Phase warp (**FN+D** oct) |
| **SHAPE · MLT SHAPE** | `2` (MLT) | Velocity mode (`XFADE` / `SWCH`) | Sample start offset | Tune (**FN+C** oct) | Loop (`AUTO` / `ON` / `OFF`) |
| **SHAPE · LAB SHAPE** | `2` (LAB) | Sub oscillator (-1 oct) | Octave (**FN+B** semi) | Stereo spread | Harmonic color / drive |
| **MOTION · AMP** | `3` | Attack | Decay | Sustain | Release |
| **MOTION · MOD** | `3` | Attack | Decay | Sustain | Mod amt (**FN+D** rel) |
| **MOTION · LFO** | `3` | Rate | Depth | Wave | Target |
| **FILTER · LP / HP / BP / NOTCH** | `4` | Cutoff | Resonance | Drive | Key tracking |
| **TONE · EQ** | `7` | Low | Mid | High | Mid freq |
| **TONE · DLY** | `7` | Mix | Time (ms) | Feedback | Sat (flat map → globe) |
| **TONE · RVB** | `7` | Reverb mix | Room size | Tape sat | Master out |
| **TONE · MOD** | `7` | FX type (`CHOR`, `PHAS`, `FLNG`, `TREM`, `CRSH`, `DRIV`) | Rate / SR / Tone | Depth / Bits / Gain | Wet mix |
| **TONE · CHD** | `7` | Chord type: `DIAT` / `DIA7` / `DIA9` + 13 fixed qualities (**FN+A** voicing: `AUTO`, `CLOS`, `INV1`, `INV2`, `OPEN`, `WIDE`) | Key `C–B` (**FN+B** scale: `MAJ`, `MIN`, `DOR`, `LYD`, `MIX`, `HMIN`, `PENT`, `NEO`) | Play mode: `CHRD`, `STRM`, `UP`, `DOWN`, `UPDN`, `DNUP`, `RAND`, `CNVG` (**FN+C** 1–3 octaves) | Arp rate (`1/4`–`1/32` BPM-synced) or Strum speed (**FN+D** gate) |

#### Sampling & shortcuts

| Combo | Action |
| --- | --- |
| **X** on `1` SMP / DRM / MLT | Switches record input between external audio (USB-C if streaming, else 3.5 mm Aux/Mic) and **TAPE** (resamples your 4-track mix + FX). |
| **FN + X** on `1` MLT | Splits the zone at the last played note: to its direct left if the note is in the top 50% of the keyboard, or to its direct right if in the bottom 50%. Recording never auto-splits. |
| **FN** / **OK** on `1` SMP / DRM / MLT | On `MLT`, tap **FN** after playing a key to toggle that zone ON/OFF for recording. Press **OK** to record into all toggled zones simultaneously (if none are toggled, **OK** auto-arms the zone under the note cursor and records into it); press **OK** again to stop and auto-save into `LIVE DRAFT` (never lost if you bump `INST` or `TYPE`). On TAPE source, starts and stops tape playback automatically. |
| **Y** / **CLR** / **SAVE** on `1` MLT | **Y** cycles velocity zone count (`1Z` / `2Z` / `3Z` / `4Z`). **CLR** cancels recording or deletes the currently highlighted zone (**FN + CLR** clears all zones). **SAVE** names and writes permanent `INSTR.SFZ` + `.WAV`s to SD. |
| **FN + TYPE** on `3` | Cycles the modulation destination (`CUT`, `RES`, `PCH`, `SHP`, `LYB`, `PAN`) on MOD or LFO. |
| **Any key** on DRM | Selects that key's slice for editing on `1` or zoomed-in on `2`. |
| **OK / X / Y / CLR** on `7` CHD | Additive chord & arpeggiator across every melodic engine (`SYN`, `STR`, `SMP`, `WT`, `MLT`, `LAB`, and tape recording; automatically bypasses `DRM` and `SEQ`). **OK** toggles `CHD` on/off, **X** toggles hands-free `HOLD`, **Y** cycles Play Mode (**FN + Y** cycles 1–3 octaves), and **CLR** unlatches & silences held notes. |

### Tape + FX

Press **LOOP** or any track button (**1–4**, **ALL**) to open the 4-track tape recorder. Tape recording and editing only fire while you're on the Tape screen, so you won't record by mistake from another page.

#### Recording & transport

| Combo | Action |
| --- | --- |
| **PLAY** | Plays or stops the tape. |
| **Hold 1 / 2 / 3 / 4** | Punch-in records onto that track while held (starts immediately if you hit a key right away). Let go to stop both recording and tape. |
| **OK** | Counts in (tape waits during the countdown), then records onto the selected track. Tap **OK** or any track button to stop recording and tape. |
| **Double-tap 1–4 or ALL** | Jumps the playhead back to `0.0` for all four tracks. |
| **Hold multiple 1–4** | Selects several tracks at once, or tap **ALL** to select all four. |
| **MUTE** or **FN + 1–4** | Mutes/unmutes selected track(s), or toggles a specific track directly. **FN + ALL** unmutes everything. |

#### Editing, copy/paste & clear

| Combo | Action |
| --- | --- |
| **X** (nothing selected) | Splits the clip at the playhead. |
| **Y** (empty clipboard) | Cycles snap mode: `OFF` → `BEAT` → `BAR` → `CLIP`. When enabled, both recording/edit points and loop ends snap to the selected grid. |
| **Hold FN + turn TYPE** | Highlights a time range on the selected track(s). Press **X** to copy (lifts a copy into the bar above while keeping the original) or **Y** to cut (lifts the segment off the track into the bar). Scrub to where you want it—the bar stays aligned to the playhead—and press **Y** to drop it in place. |
| **FN + CLR** over a clip | Cuts (lifts) that whole clip off the track into the top bar. Press **Y** anywhere to drop it. |
| **Double-tap FN** over a clip | First double-tap copies that whole clip into the lifted bar. Double-tap **FN** again over any clip to drop it flush against the end of that clip. |
| **FN + X / FN + Y** | Undo / Redo. |
| **Tap CLR** | Cancels FX placement, clears a selection/clipboard, or deletes the clip or FX under the playhead. Fires on release. |
| **Hold CLR + 1–4 / ALL** | Wipes an entire track, or all four tracks. |

#### Non-destructive Tape FX & knobs

| Combo | Action |
| --- | --- |
| **MENU → TYPE → MENU** | Drops an FX start point at the playhead, scrubs to the end, and places the FX block. Tap **CLR** before finishing to cancel. |
| **Hold MENU + 1–4 / ALL** | Applies an FX across the entire length of that track (or all four tracks). |
| **UP / DOWN** over an FX | Switches the FX type: `SPEED`, `VOL`, `GRAIN`, `FILT`, `CRUSH`, `SPACE`. Turn **A–D** to tweak its four parameters. |
| **A / B / C / D** over a clip | Clip speed (25–400%), gain (0–200%), pan, fade ms (**FN + D** reverses the clip). **+ / -** nudges the last touched clip parameter. |
| **A / B / C / D** on empty tape | Tape speed (`-400%` to `+400%`), selected track volume (0–200%), scrub position, loop mode: `OFF`, `ALL` (`0.0` to last clip), `SNGL` (independent per-track playheads looping each track on its own length), or `1`–`4` (all tracks loop on track 1, 2, 3, or 4's start-to-end span). Tap **LOOP** while on Tape to cycle loop modes anytime. |

### Endless Sequencer

Press **PTN** to open the polyphonic Endless Sequencer. Pressing keys together logs a chord onto a single step instead of spreading them across separate steps.

| Combo | Action |
| --- | --- |
| **OK** (or turn **TYPE**) | Toggles step recording on/off. When on, play notes or chords to append steps. |
| **Hold key + `+`** | Extends that note into the next step as a continuous tie (shown as a connected blue bar, distinct from playing the same note twice). |
| **`+`** (or **Y**) | Adds a rest step when no key is held. |
| **`-`** (or **X**) | Deletes the last step. |
| **CLR** (or **FN + X**) | Clears the entire sequence. |
| **Hold key(s)** while stopped | With step rec off, plays the sequence transposed to the key(s) you're holding. Hold multiple keys to layer transpositions in sync. |
| **PLAY** | Starts or stops latched playback. While playing, tapping a key queues a transpose for the next loop repeat without sounding a stray note. |
| **A / B / C / D** | Step rate (`1/4`, `1/8`, `1/16`, `1/32`), swing, gate length, and BPM. |

### Mem + Projects

Everything persists on the FAT32 SD card. Sampler and drum patches automatically save and reload their own WAV audio alongside the patch settings.

| Where / Combo | Action |
| --- | --- |
| **MEM** tabs | Turn **TYPE**, **B**, or press **+ / -** to switch between `PATCH`, `SMP`, and `RAM`. Scroll slots with **UP / DOWN** or **A**. |
| **OK / X / Y** on MEM | **OK** loads (or saves into an empty slot; prompts if you have unsaved edits: **OK** save & name, **CLR** discard). **X** deletes. **Y** renames. |
| **6** Project Hub | Use **UP / DOWN** (or **TYPE** / **A**) and **OK** to Save, Retitle, Switch Project, Export a 48 kHz stereo WAV mixdown, or Delete. |
| **Switch Project** list | **OK** opens a project or starts `+ NEW PROJECT`. **X** deletes, **Y** retitles, **CLR** goes back to the active project hub. |
| **Name Editor** | **A**, **TYPE**, or **UP / DOWN** picks the letter. **B** or **+ / -** moves the cursor (past the end adds a letter). **OK** confirms. **CLR** backspaces from the end or cancels. |

### Setup + I/O

Press **5** for Setup. Each encoder owns one setting directly—no cursor scrolling needed.

| Control / Port | What it does |
| --- | --- |
| **TYPE** | Tempo (40–240 BPM). Hold **FN** for 0.5 BPM steps. |
| **A** (**FN + A**) | Aux/Mic preamp gain from `0 dB` Line-In up to `+54 dB` Mic (turns on 2.5V mic bias past 45%). Hold **FN + A** to toggle live input monitoring. |
| **B** | MIDI channel (1–16). |
| **C** (**FN + C**) | Keyboard velocity curve (`OFF`, `SOFT`, `LINEAR`, `HARD`, `WIDE`) with live curve graph. Hold **FN + C** to toggle Retro / Minimal style. |
| **D** | Auto Save on/off (restores your live session on power-up). |
| **OK** on Setup | Opens the built-in Credits card (**OK** / **CLR** to close). |
| **USB-C** | Class-compliant 48 kHz stereo audio in/out and USB-MIDI in/out. Incoming USB audio feeds the sampler and monitor bus automatically. |
| **5-Pin MIDI IN / OUT** | Full-range notes, GM drum mapping on Drum Slicer, Program Change patch recall, CC 123 All Notes Off, and sequencer MIDI output. |
| **AUX IN / HP / LINE OUT** | Stereo 3.5 mm Aux In (`0 dB` line level and live thru by default), stereo Headphones with automatic plug detect, and stereo Line Out L/R. |
| **SYNC IN / OUT** | Analog 2 PPQN clock. Incoming pulses lock BPM automatically; Sync Out pulses whenever Tape, Sequencer, or Metronome is running. |

## Repository
Much of the work on EP1 OS was reverse engineering the ELZ_1 Play. The instrument has no signing or cryptographic signatures, so it was just a matter of mapping hardware to their respective codes and figuring out how to load the firmware using the built-in bootloader. A full hardware map is in `docs/hardware_map.md`.

EP1 OS uses both simple line art (throughout most of the interface) and some more detailed, image-like art (in the filters menu). The tools in `tools/gen_art.py` are helpful.

There is a full desktop simulator for the ELZ_1 Play under `platform/desktop`.

## Credits

- [Open-XY & Open-XY Core Machines](https://github.com/etcetc000/open-xy) (MIT) — inspiration for the `LAB` 8-engine synth
- [Mutable Instruments Braids / Plaits](https://github.com/pichenettes/eurorack) by Émilie Gillet (MIT) — inspiration for the `BRAIDS CSW`, `BRAIDS FLD`, and `CHORD` engines
- [SFZ Format Specification](https://sfzformat.com/) (Open Spec) — velocity-layered multisample mapping parsed from `SD:/MultiSamples/`
- [Xfer Serum](https://xferrecords.com/products/serum) `.wav` wavetable convention & [Surge XT](https://surge-synthesizer.github.io/) (GPL-3.0, optional test wavetables only; zero Surge code linked)
- [Cytomic Linear Trapezoidal SVF](https://cytomic.com/files/dsp/SvfLinearTrapOptimised2.pdf) by Andrew Simper (Public Paper)
- [Bubbler One](https://fonts.google.com/specimen/Bubbler+One) typeface by Brenda Gallo (SIL OFL 1.1)
- [TI C6000 Code Generation Tools](https://www.ti.com/tool/C6000-CGT) v8.5.0.LTS, [MSYS2 / MinGW-w64 GCC](https://www.msys2.org/), [Python 3](https://www.python.org/), [Pillow](https://python-pillow.org/), and Win32 / Multimedia Audio API

See the full Credits page at [site/credits.html](site/credits.html).
