# First sounds example — Spec

> - **Template:** v1 · **ID:** audio-example
> - **Status:** ready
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
- Keys: space plays the effect; `m` toggles the music bus between volume 1 and 0; `q` quits.
  Keys are read without Enter: `_kbhit`/`_getch` on Windows, raw `termios` mode on macOS, restored
  on exit.
- It calls `update()` about every 10 ms and prints message-sink output to stderr.
- It exits with a non-zero status and a message for a missing file or a failed load.

## Modules and interfaces

### first_sounds  (examples/first_sounds/main.cpp)

The example program; it owns its file bytes for the device's lifetime.

**Acceptance:**
- Run with no arguments, it prints its usage and exits non-zero.
- Run with a missing file, it names the file and exits non-zero.

## Build

**Milestone:** [First sounds](README.md)

**Read first:** `include/ngen/audio/`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| examples/first_sounds/main.cpp | create | code |
| CMakeLists.txt (`first_sounds` target, behind `NGEN_BUILD_EXAMPLES`, default ON) | modify | config |

**Fixed:** usage and keys as above; the file opens with
`// Spec: audio-example. Behaviour changes go through it.`
**Free:** console handling details.

**Done when:**
- *Agent-checkable:* it builds on Windows; the two acceptance criteria hold when run.
- *Human check:* none of its own: the milestone check runs it.

**Delegation:** Sonnet implementer, light review. A small program on the public API.
