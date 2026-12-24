# Dreamcast port

The arcade program of this repository, built natively for the Dreamcast. Nothing here changes the arcade build.
Graphics and samples come from your own `rom/sfiii3.zip` and `rom/sfiii3nr1.zip`.

Status: feasibility prototype. The game code itself does not run on the console yet.

- `proto/` draws two fighters over a stage. The fighters stay in main RAM in the ROM's compressed form and each
  pattern is unpacked into video RAM when it is shown. It checks every pattern against the asset tool, then times a
  new pattern for both fighters on every frame. The first result stays on screen.
- `tools/mkproto.py` makes its data file, `tools/cps3gfx.py` reads the graphics SIMMs.
- `tools/sndset.py` adds up the samples each match needs in sound RAM.
- `emu/` runs an ELF in a headless Flycast container and keeps its serial log and screenshots.

Build, from `proto/`, inside `kallistios/dc-kos-toolchain:15.1.0-dev-amd64`:

    make            # ../../build/dreamcast/proto.elf
    make cdi        # and a disc image

The outputs contain ROM data: keep them out of the repository.
Flycast does not model the SH-4's memory timing exactly, so times from it are a guide; a real console decides.
