# Audio device — Spec

> - **Template:** v1 · **ID:** audio-device
> - **Status:** ready
> - **Blocked by:** [Mixer](mixer.md), [Worker](worker.md), [Sound bank](bank.md), [Worker](worker.md) › `Discard an owner's jobs`
> - **Background (not needed to build):** Feature: [ngen_audio](README.md) · Design: none · Technical: [audio](../technical/audio.md) · Inputs: none

## Goal

`AudioDevice` is ngen_audio's public face: a game creates one, loads banks into it, plays sounds
and controls them by handle, and calls `update()` once a frame. It opens the default output
through miniaudio (or a fake backend in tests), and ties the mixer, worker and bank store together.

## Scope

**In:** the public API; the backend interface with its miniaudio and fake implementations;
following the default output device; voice handles; the message sink.
**Out (non-goals):** file I/O; choosing a non-default device; recording; 3D audio.

## Constraints and key decisions

- Every `AudioDevice` call is made from one game thread.
- The device renders 48 kHz stereo float; miniaudio converts to the output's own format and rate.
- The output follows the system default device as miniaudio's rerouting does; each reroute is
  reported to the message sink at the next `update()`. When the system stops the device, the next
  `update()` restarts it, reporting an error to the sink if that fails.
- Voice handles come from a `HandlePool<Voice>` on the game thread, holding at most
  2 × `maxVoices` live handles. A voice handle stays live until `update()` takes its `VoiceEnded`.
- `play` never fails loudly: when it can't play (a sound not `Ready`, a stale handle, a full queue,
  no handle left), it returns a null handle and reports why to the sink. A null or stale voice
  handle passed to a control is ignored. A control or `play` given a volume, pitch or pan that
  is not finite is ignored and reported as a warning; finite values are passed on, the mixer
  clamping pan and pitch.
- A streamed sound's play starts reading its stream from where it is. Playing it again while its
  voice lives cuts that voice at once, with no ramp, because the bank gives a streamed sound
  `maxConcurrent` 1 and `onLimit` `StopOldest`; the old voice's handle then ends as `Stolen`.
- ngen_audio prints nothing: diagnostics go to the message sink, and with none set are discarded.

## Modules and interfaces

### AudioDevice  (include/ngen/audio/audio_device.h, source/device/audio_device.cpp)

The public class; forwards to `DeviceImpl` held by `unique_ptr`. Move-only.

**Interface:**
- `static std::expected<AudioDevice, Error> create(const AudioDeviceDesc&)`;
  `AudioDeviceDesc { std::vector<std::string> buses; uint32_t maxVoices = 64; size_t memoryBudget = 64 MiB; MessageSink messageSink; }`.
  `MessageSink` = `std::function<void(Severity, std::string_view)>`, `Severity` = `Warning`, `Error`.
  A bus's `BusId` is its index in `buses`.
- `std::expected<BankLoad, Error> loadBank(std::span<const BankEntry>)`, `void unloadBank(Handle<Bank>)`,
  `std::expected<BankState, Error> bankState(Handle<Bank>) const`.
- `Handle<Voice> play(Handle<Sound>, const PlayParams& = {})`; `PlayParams { float volume = 1; float pitch = 1; float pan = 0; }`,
  multiplied with the entry's volume.
- `void stop(Handle<Voice>)`, `setVolume`, `setPitch`, `setPan(Handle<Voice>, float)`, `bool isPlaying(Handle<Voice>) const`.
- `void setBusVolume(BusId, float)`, `void setMasterVolume(float)`.
- `void update()`: runs the worker's completions, retries pending bank releases, takes every mixer event (freeing ended voice
  handles, releasing banks, reporting a warning when `underrunCount` has grown), and handles device notifications.

### AudioBackend  (source/device/audio_backend.h)

The output contract: an abstract class (deleted copies, virtual destructor) that pulls 48 kHz
stereo float blocks from a render function and reports what happened to the output.

**Interface:**
- `std::expected<void, Error> start(RenderFunction&)`, `void stop()`, where `RenderFunction` is an
  abstract class with `virtual void render(std::span<float>) = 0`.
- `std::vector<BackendNotice> takeNotices()` (game thread): reroutes and stops since the last call.

Implementations, both `final`:
- `MiniaudioBackend` (source/device/miniaudio_backend.*): `ma_device` playback, f32, 2 channels,
  48 000 Hz; its notification callback sets atomic flags read by `takeNotices`.
- `FakeBackend` (tests/…): `start` keeps the function; the test pulls blocks with `pull(frames)`,
  and can inject notices.

**Requirements:**
- `create` returns `InvalidArgument` for no buses, `maxVoices` 0, or a `memoryBudget` of 0; a backend
  failure names the miniaudio function and its result.
- `loadBank` returns `InvalidArgument`, naming the entry, for a `BusId` outside `buses`.
- Destroying the device stops the backend, then destroys the bank store (which frees every bank),
  then the worker, then the mixer, because the bank store needs the worker alive to discard its jobs.
- The device creates its bank store with `streamBufferFrames` 24 000, the bank's Tunables default.

**Acceptance** (through `FakeBackend`, except the last):
- A ready resident sound played, then 2 blocks pulled: the blocks are non-silent; once its frames are
  used up and `update()` runs, `isPlaying` is false.
- `play` of a sound in a `Loading` bank returns a null handle and reports one warning.
- With `maxVoices` 2 and three plays at priority 0, `update()` frees the stolen voice's handle.
- `setBusVolume(music, 0)` silences voices on that bus within `kRampFrames`, leaving others.
- `unloadBank` of a playing bank: after a pull and `update()`, its voices' handles are freed and its
  memory is released.
- A reroute notice is reported as one warning at the next `update()`.
- Playing a streamed sound twice before `update()`: the first voice ends `Stolen` and its handle is
  freed at the next `update()`; the second plays.
- (label `device`) Creating a device on the real default output, playing a 0.2 s sound to its end
  and destroying the device sends nothing to the message sink.

## Build

**Milestone:** [First sounds](README.md)

**Read first:** `source/mixer/`, `source/worker/`, `source/bank/`, `include/ngen/audio/`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| include/ngen/audio/audio_device.h | create | code |
| source/device/… (`DeviceImpl`, `AudioBackend`, `MiniaudioBackend`) | create | code |
| tests/device/… (`FakeBackend` and tests) | create | code |
| CMakeLists.txt (`device` test label) | modify | config |
| source/miniaudio_impl.cpp (miniaudio's and stb_vorbis's implementation, moved out of source/bank/sound_decoder.cpp) | create | code |

**Fixed:** the public interface above; each created file opens with
`// Spec: audio-device. Behaviour changes go through it.`
**Free:** `DeviceImpl`'s internal structure, the tests.
**Guardrails:** miniaudio and stb_vorbis are implemented once, in `source/miniaudio_impl.cpp`, with
device I/O enabled; every other file includes their headers only. The render function the backend calls is the mixer's `render` and nothing that
allocates or locks. Miniaudio's notification callback only sets atomics.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test; the
  Windows checks pass, `device` tests included.
- *Human check:* none: the milestone check hears it.

**Delegation:** deep implementer, full review. Composes the threaded parts; public interface.
