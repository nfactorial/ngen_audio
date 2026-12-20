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

Check: once ngen_core is pushed to `github.com/nfactorial/ngen_core` with its `v0.1.0` tag (yours
to do, outside the run; E.F1), a fresh clone configures and builds with the plain `windows` and
`macos` presets, and
`first_sounds` given an Ogg whose audio is corrupted partway through as its music prints one
warning when the music stops.

### Milestone: 3D sound

Check: in `first_sounds`, a sound moving around the listener audibly pans and fades with distance.

- 3D attenuation and panning against a listener (Mixer).
- Move a sound around the listener in the first sounds example (First sounds example).

### Later

- Android and iOS: AAudio latency, the iOS audio session and its interruptions (Audio device).
