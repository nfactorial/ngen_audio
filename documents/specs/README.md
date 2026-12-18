# ngen_audio

> - **Template:** v1
> - **Area:** the ngen audio package: output device, mixer, buses and streaming

ngen_audio plays music and sound effects for smaller games. A miniaudio backend drives the
platform's output (WASAPI, Core Audio, AAudio); a fake backend lets the mixing logic be tested
without audio hardware. It depends on ngen_core and nothing of the renderer's.

## Specs

None yet.

## Not yet planned

### Milestone: First sounds

Check: the example plays a sound effect on a key press over looping music, on Windows and macOS.

- Output device: open the default output through miniaudio, at the device's own rate, and report
  failures as `ngen::Error`.
- Resident sounds: load a WAV into memory and play it, named by a handle.
- Streamed music: decode an Ogg file a chunk at a time off the audio thread, with looping.
- Mixer and command queue: the game thread sends play, stop and volume commands through a
  lock-free queue; the mixer is a function of its voices and commands, tested through the fake backend.
- Buses: Music, SFX and UI buses, each with its own volume.

### Later

- Voice limits and priority, so a burst of sounds drops the quietest.
- 3D attenuation and panning against a listener.
- Android and iOS: AAudio latency, the iOS audio session and its interruptions.
