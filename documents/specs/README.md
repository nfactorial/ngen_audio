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

- Give the worker a way for a caller to wait for, or flush, its own submitted jobs, and have
  `~BankStore` use it in place of polling `runCompleted()` every 1 ms, which runs every other
  user's completions during teardown (Worker, Sound bank; decided: plan it into this milestone;
  3.D2, 3.F1).
- Replan the Audio device to match what was built (Audio device; decided: back to draft; 4.W1):
  teardown is the backend, then the `BankStore`, then the worker, since `~BankStore` needs the
  worker alive; "within `rampFrames`" reads `kRampFrames`; say what replaying a streamed sound
  does, given that a stopping voice still counts toward its `maxConcurrent` of 1 (with `Ignore`
  the new play is dropped, with `StopOldest` the old voice is cut with no ramp); state the
  `streamBufferFrames` the device passes to the `BankStore`.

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
