# EP1 OS
EP1 OS is a drop-in firmware replacement for the ELZ_1 Play. 

It changes the ELZ_1 Play from an experimental synthesizer to a more conventional groovebox or idea machine. EP1 OS features a four-track tape-style looper, an endless sequencer, a sample editor, a three-voice synthesizer, and a physically-modeled string instrument.

A full manual and set of all views is available on the [site](https://ep1.choi.kim).

## Repository
Much of the work on EP1 OS was reverse engineering the ELZ_1 Play. The instrument has no signing or cryptographic signatures, so it was just a matter of mapping hardware to their respective codes and figuring out how to load the firmware using the built-in bootloader. A full hardware map is in `docs/hardware_map.md`.

EP1 OS uses both simple line art (throughout most of the interface) and some more detailed, image-like art (in the filters menu). The tools in `tools/gen_art.py` are helpful.

There is a full desktop simulator for the ELZ_1 Play under `platform/desktop`.
