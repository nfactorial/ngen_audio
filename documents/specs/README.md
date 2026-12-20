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

### Milestone: Sturdier first sounds

Check: a fresh clone configures and builds with the plain `windows` and `macos` presets, and
`first_sounds` given a truncated Ogg as its music prints a warning when the music ends early.

- Publish ngen_core: `cmake/dependencies.cmake` pins `https://github.com/nfactorial/ngen_core.git`
  at `v0.1.0`, which doesn't exist, so a fresh checkout configures only with a local
  `FETCHCONTENT_SOURCE_DIR_NGEN_CORE`. Push it and tag `v0.1.0`, or point the URL at where it
  lives (concerns no spec; E.F1).
- Reject a sound bank entry whose volume isn't finite: the store accepts +inf today, which the
  device guards against only at `play` (Sound bank; 7.F1).
- Report a stream that ends early, on a decode read error or a loop rewind that reads nothing,
  through the device's message sink rather than silently (Sound bank, Audio device; 3.D1).
- Say in CLAUDE.md how an identity-only type such as `JobOwner`, compared by address, declares its
  copies: the ownership rules cover only interfaces, resource owners and scope guards (concerns no
  spec; 6.F1).

### Milestone: 3D sound

Check: in `first_sounds`, a sound moving around the listener audibly pans and fades with distance.

- 3D attenuation and panning against a listener (Mixer).
- Move a sound around the listener in the first sounds example (First sounds example).

### Later

- Android and iOS: AAudio latency, the iOS audio session and its interruptions (Audio device).
