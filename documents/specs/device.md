# Audio device — Spec

> - **Template:** v1 · **ID:** audio-device
> - **Status:** built
> - **Blocked by:** [Mixer](mixer.md), [Worker](worker.md), [Sound bank](bank.md)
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
- The mixer's command queue holds 1024 commands, more than the game thread queues between two
  blocks of output.
- The output follows the system default device as miniaudio's rerouting does; each reroute is
  reported to the message sink as a warning at the next `update()`. When the system stops the
  device, the next `update()` restarts it, reporting an error to the sink if that fails; a
  successful restart is not reported.
- A stream that ends early (see [Sound bank](bank.md)) is reported to the sink as one warning at
  the next `update()`, naming the call (`update`), the sound's bank entry index and the reason; a
  stream is reported once.
- Voice handles come from a `HandlePool<Voice>` on the game thread, holding at most
  2 × `maxVoices` live handles. A voice handle stays live until `update()` takes its `VoiceEnded`.
- `play` never fails loudly: when it can't play, it returns a null handle and reports why to the
  sink as a warning. It can't play for:
  - a volume, pitch or pan that is not finite;
  - a sound that isn't `Ready`, or a null or stale sound handle, which share one message;
  - an entry volume × play volume that isn't finite, which has its own message;
  - every voice handle in use (2 × `maxVoices` live);
  - a full command queue.

  A play the mixer drops after it was queued (`Dropped`) is not reported: its handle ends at the
  next `update()`.
- A null or stale voice handle passed to a control is ignored. A control given a volume, pitch or
  pan that is not finite is ignored and reported as a warning, and so is `play`'s: that check comes
  before the handle check, so a null handle with a non-finite value is still reported. Finite
  values are passed on, a negative volume included, and the mixer clamps pan and pitch.
- A control dropped because the mixer's command queue is full is reported as a warning naming the
  call. `setBusVolume` with a `BusId` outside `buses` is ignored and reported as a warning.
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
- `Handle<Voice> play(Handle<Sound>, const PlayParams& = {})`, whose result may be ignored;
  `PlayParams { float volume = 1; float pitch = 1; float pan = 0; }`, volume multiplied with the
  entry's.
- `void stop(Handle<Voice>)`, `setVolume`, `setPitch`, `setPan(Handle<Voice>, float)`, `bool isPlaying(Handle<Voice>) const`.
- `void setBusVolume(BusId, float)`, `void setMasterVolume(float)`.
- `void update()`: runs the worker's completions, retries pending bank releases, reports the streams
  that have ended early, takes every mixer event (freeing ended voice handles, releasing banks,
  reporting a warning when `underrunCount` has grown), and handles device notifications. It collects
  stream failures before it handles the mixer's events, so a stream whose bank is released in the
  same `update()` is still reported.

### AudioBackend  (source/device/audio_backend.h)

The output contract: an abstract class (deleted copies, virtual destructor) that pulls 48 kHz
stereo float blocks from a render function and reports what happened to the output.

**Interface:**
- `std::expected<void, Error> start(RenderFunction&)`, `void stop()`, where `RenderFunction` is an
  abstract class with `virtual void render(std::span<float>) = 0`. Starting again after a stop, by
  `stop()` or by the system, is allowed; stopping a backend that isn't running does nothing.
- `std::vector<BackendNotice> takeNotices()` (game thread): reroutes and stops by the system since
  the last call, one notice for each reroute.

Implementations, both `final`:
- `MiniaudioBackend` (source/device/miniaudio_backend.*): `ma_device` playback, f32, 2 channels,
  48 000 Hz, opened at the first `start()`. Its notification callback only sets atomics: a reroute
  counter and a system-stop flag, which `takeNotices` reads, and a flag set by its own `stop()` so
  that stop isn't taken for the system's.
- `FakeBackend` (tests/…): `start` keeps the function; the test pulls blocks with `pull(frames)`,
  and can inject notices.

**Requirements:**
- `create` returns `InvalidArgument` for no buses, `maxVoices` 0, or a `memoryBudget` of 0; a backend
  failure names the miniaudio function and its result.
- `loadBank` returns `InvalidArgument`, naming the entry, for a `BusId` outside `buses`.
- Destroying the device stops the backend, then destroys the bank store (which frees every bank),
  then the worker, then the mixer, because the bank store needs the worker alive to discard its jobs.
- The device creates its bank store with `streamBufferFrames` 24 000, the bank's Tunables default.
- The render function the backend calls is the mixer's `render` and nothing that allocates or locks.

**Acceptance** (through `FakeBackend`, except the last):
- A ready resident sound played, then 2 blocks pulled: the blocks are non-silent; once its frames are
  used up and `update()` runs, `isPlaying` is false.
- `play` of a sound in a `Loading` bank returns a null handle and reports one warning.
- With `maxVoices` 2 and three plays at priority 0, `update()` frees the stolen voice's handle.
- `setBusVolume(music, 0)` silences voices on that bus within `kRampFrames`, leaving others.
- `unloadBank` of a playing bank: after a pull and `update()`, its voices' handles are freed and its
  memory is released.
- Each reroute notice is reported as one warning at the next `update()`.
- Playing a streamed sound twice before `update()`: the first voice ends `Stolen` and its handle is
  freed at the next `update()`; the second plays.
- With a looping streamed sound whose rewind to the start fails, the next `update()` after the
  failure sends exactly one warning naming the entry index and the miniaudio call; later `update()`
  calls send none for it.
- A streamed sound fails, its bank is unloaded and the mixer releases it before the next `update()`:
  that `update()` sends exactly one warning for it.
- After a streamed sound's stream ends early, its voice ends once the frames already buffered have
  been read, as it does at a normal end.
- (its own executable, label `device`) Creating a device on the real default output, playing a 0.2 s
  sound to its end and destroying the device sends nothing to the message sink.

### miniaudio build  (source/miniaudio_impl.cpp, source/miniaudio_error.h)

Implements miniaudio and stb_vorbis once, with device I/O enabled, and builds the error for a
failed miniaudio call.

**Interface:**
- `source/miniaudio_impl.cpp` is the one translation unit that implements miniaudio and stb_vorbis;
  every other file includes their headers only.
- `maError(call, result)` (`source/miniaudio_error.h`): an `Error` naming the miniaudio call and its
  result.

## Pending changes

### 3D sound API  [ready]

**Blocked by:** [Mixer](mixer.md) › `3D voices`
**Milestone:** [3D sound](README.md)

**Brief:** The device exposes spatial voices: a play can carry a position and distances, a voice's
position can be moved, and the listener can be set. Values are checked on the game thread as the
other controls' are, so the mixer only ever sees valid ones.

**Changes:**
- **Replace** (Scope › Out): "file I/O; choosing a non-default device; recording; 3D audio." →
  "file I/O; choosing a non-default device; recording."
- **Replace** (AudioDevice › Interface): "`PlayParams { float volume = 1; float pitch = 1; float pan = 0; }`,
  volume multiplied with the entry's." → "`PlayParams { float volume = 1; float pitch = 1; float pan = 0; std::optional<SpatialParams> spatial; }`,
  volume multiplied with the entry's; `SpatialParams { Vec3 position; float minDistance = 1; float maxDistance = 50; }`.
  A play with `spatial` set makes a spatial voice (see [Mixer](mixer.md)), whose `pan` is unused."
- **Add** (AudioDevice › Interface): `void setPosition(Handle<Voice>, Vec3)` and
  `void setListener(const Listener&)`.
- **Replace** (Constraints › `play`'s list): "a volume, pitch or pan that is not finite;" → "a
  volume, pitch or pan that is not finite, or, for a spatial play, a position or distance that is
  not finite, a `minDistance` ≤ 0, or a `maxDistance` ≤ `minDistance`;" (each reported as a warning
  naming `play` and the value's name).
- **Add** (Constraints and key decisions):
  - `setPosition` follows the controls' rules: a null or stale handle is ignored; a position that
    isn't finite is ignored and reported as a warning, checked before the handle; on a voice that
    isn't spatial it is passed on, and the mixer ignores it.
  - `setListener` with a value that isn't finite, a zero-length `forward` or `up`, or `forward` and
    `up` parallel (|forward × up| below 1e-6 · |forward| · |up|) is ignored and reported as a
    warning naming `setListener`. A dropped `setPosition` or `setListener` for a full command queue
    is reported as the other controls' are.
- **Add** (AudioDevice › Acceptance, through `FakeBackend`):
  - A spatial play of a constant mono sound at (0, 0, −4), `minDistance` 1: after the ramp, both
    channels are 0.25 · cos(π/4) ≈ 0.17678.
  - A spatial play with `maxDistance` equal to `minDistance` returns a null handle and reports one
    warning.
  - `setListener` with `forward` (0, 1, 0) and `up` (0, 2, 0) reports one warning and changes no
    output.
  - `setPosition` with a NaN coordinate reports one warning, even on a null handle.
  - existing tests still pass, each checking what it checked.

**Read first:** source/device/device_impl.cpp, include/ngen/audio/audio_device.h.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| include/ngen/audio/audio_device.h `PlayParams`, `SpatialParams`, `setPosition`, `setListener` | modify | code |
| source/device/audio_device.cpp, device_impl.h, device_impl.cpp | modify | code |
| tests/ device tests | modify | code |

**Fixed:** the names and defaults above; `SpatialParams` and `Vec3` stay plain aggregates.
**Free:** how messages are worded beyond naming the call and the value.
**Guardrails:** `play`'s spatial checks come with its other value checks, before the sound-handle
check, as the existing order is.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test; the
  Windows checks in CLAUDE.md pass.
- *Human check:* none of its own; the milestone check proves it by ear.

**Delegation:** Sonnet implementer, full review. It changes the public API.
