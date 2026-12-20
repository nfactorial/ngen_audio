# First sounds example — Spec

> - **Template:** v1 · **ID:** audio-example
> - **Status:** built
> - **Blocked by:** [Audio device](device.md)
> - **Background (not needed to build):** Feature: [ngen_audio](README.md) · Design: none · Technical: none · Inputs: none

## Goal

A console program that shows ngen_audio working: looping streamed music, with a sound effect
played on each key press. It is the first milestone's check, run on Windows and macOS.

## Scope

**In:** reading two files the user names, one bank, key handling in the console, quitting cleanly.
**Out (non-goals):** a window, graphics, settings, bundled audio files.

## Constraints and key decisions

- Usage: `first_sounds <music.ogg> <effect.wav>`. The example reads both files into memory itself;
  the music is a looping streamed entry on bus `Music`, the effect a resident entry on bus `SFX`
  with `maxConcurrent` 8 and `StopOldest`.
- The music starts playing once the bank is `Ready`; the example calls `update()` while it waits.
- Keys: space plays the effect; `m` mutes the music bus by setting its volume to 0 and unmutes it by
  setting it to 1; `q` quits. Keys are read without Enter: `_kbhit`/`_getch` on Windows, raw `termios`
  mode on macOS, restored on exit.
- It calls `update()` about every 10 ms and prints message-sink output to stderr.
- It exits with a non-zero status and a message for a missing file or a failed load. A file that
  can't be opened counts as missing; an empty file fails at bank load.
- The `first_sounds` target is built behind `NGEN_BUILD_EXAMPLES` (default ON); its command-line
  tests exist only when `NGEN_BUILD_TESTS` is on as well.

## Modules and interfaces

### first_sounds  (examples/first_sounds/main.cpp)

The example program; it owns its file bytes for the device's lifetime.

**Acceptance:**
- Run with no arguments, it prints its usage and exits non-zero.
- Run with a missing file, it names the file and exits non-zero.
