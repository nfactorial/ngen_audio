# ngen_audio

> - **Template:** v1
> - **Area:** the ngen audio package: output device, mixer, buses and streaming
> - **Design:** none · **Technical:** [audio](../technical/audio.md)

ngen_audio plays music and sound effects for smaller games. A miniaudio backend drives the
platform's output (WASAPI, Core Audio, AAudio); a fake backend lets the mixing logic be tested
without audio hardware. It depends on ngen_core and nothing of the renderer's.

## Specs

- [Mixer](mixer.md): voices, buses and the master at 48 kHz, and the command and event queues
  between the game and audio threads.
- [Worker](worker.md): the module's background thread, running load jobs and refilling streams.
- [Sound bank](bank.md): banks of sounds loaded in the background from the caller's bytes, within
  a memory budget.
- [Audio device](device.md): the public `AudioDevice`, its output backends, and `update()`.
- [First sounds example](example.md): a console program playing music and a sound effect.

## Not yet planned

### Milestone: First sounds

Check: on Windows and on macOS, `first_sounds <music.ogg> <effect.wav>` loops the music, plays the
effect on each space press (rapid presses overlap), and `m` mutes and unmutes the music.

- Give the tests one shared wait helper in place of the `waitUntil`/`kTimeout` copies in the worker
  and bank tests and the device tests' `updateUntil` (tests only, no spec; decided: plan into this
  milestone; 7.F2).
- Move the shared test sound data and `callbackOver` from `tests/bank/test_sound_data.*` to a shared
  tests folder with a neutral header, since the device tests use them too (tests only, no spec;
  decided: plan into this milestone; 7.F3).

### Later

- 3D attenuation and panning against a listener (Mixer).
- Android and iOS: AAudio latency, the iOS audio session and its interruptions (Audio device).
- Report a stream that ends early, on a decode read error or a loop rewind that reads nothing,
  through the device's message sink rather than silently (Sound bank, Audio device; 3.D1, kept
  silent for now).
- Publish ngen_core: `cmake/dependencies.cmake` pins `https://github.com/nfactorial/ngen_core.git`
  at `v0.1.0`, which doesn't exist, so a fresh checkout configures only with a local
  `FETCHCONTENT_SOURCE_DIR_NGEN_CORE`. Push it and tag `v0.1.0`, or point the URL at where it
  lives (concerns no spec; E.F1).
- Reject a sound bank entry whose volume isn't finite: the store accepts +inf today, which the
  device guards against only at `play` (Sound bank; 7.F1).
- Say in CLAUDE.md how an identity-only type such as `JobOwner`, compared by address, declares its
  copies: the ownership rules cover only interfaces, resource owners and scope guards (concerns no
  spec; 6.F1).
