# Mixer — Spec

> - **Template:** v1 · **ID:** audio-mixer
> - **Status:** ready
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [ngen_audio](README.md) · Design: none · Technical: [audio](../technical/audio.md) · Inputs: none

## Goal

The mixer turns its voices into one block of 48 kHz interleaved stereo float output at a time. It
owns the voice slots, the buses and the master bus, and the two lock-free queues between the game
thread and the audio thread: commands in, events out. It has no device and no thread of its own:
whatever drives the output calls `render`, so the whole of its behaviour is testable by calling it
directly.

## Scope

**In:**
- Voice slots, voice stealing by priority, and each sound's limit on concurrent voices.
- Buses with their own volume, all feeding a master bus with its own volume.
- Volume, pitch and pan per voice, with volume changes ramped.
- Resident sounds (whole PCM in memory) and streamed sounds (read from a `StreamBuffer`).
- The command queue (game thread → audio thread) and event queue (audio thread → game thread).
- `StreamBuffer`: the single-writer, single-reader ring of PCM a streamed voice reads.

**Out (non-goals):**
- Decoding, loading, sample-rate conversion of sources, and owning sound memory.
- Opening an output device, or any thread.
- Effects (filters, reverb), nested buses, 3D attenuation and panning.

## Constraints and key decisions

- The mixer runs at 48 000 Hz, stereo, 32-bit float, interleaved (L, R). Every source it reads
  is already at 48 kHz, with 1 or 2 channels.
- `render` is real-time: it never allocates, locks, waits or does I/O, because it runs on the
  audio thread. Everything it uses is allocated when the mixer is constructed.
- One game thread calls `send` and `receive`; one audio thread calls `render`. Each queue has
  exactly one writer and one reader.
- A voice is named by a `Handle<Voice>` chosen by the caller of `send`; the mixer stores it and
  finds a voice by linear search over its slots, because the slot count is small (tens).
- Volumes are linear gains. A voice's effective gain is its volume × its bus's volume × the
  master volume; "quietest" compares voice volume × bus volume.
- Every gain change (voice, bus, master) ramps linearly to its target over `rampFrames`
  frames. A voice that is stopped ramps to silence over `rampFrames`, then ends. A voice that is
  stolen ends at once, because its slot is needed in the same block.
- Pan is in [−1, 1]. A mono source is panned with constant power (gain L = cos θ, R = sin θ,
  θ = (pan + 1)·π/4). A stereo source is balanced: pan < 0 scales R by (1 + pan), pan > 0
  scales L by (1 − pan).
- Pitch is a playback-rate ratio, clamped to [`pitchMin`, `pitchMax`]. Pitch ≠ 1 resamples
  with linear interpolation; pitch 1 reads frames directly.

## Modules and interfaces

### Mixer  (source/mixer/mixer.h, source/mixer/mixer.cpp)

Mixes voices into buses and the master, applying commands at the start of each block and
reporting what ended. It owns the voice slots, the bus gains and both queues.

**Interface:**
- `Mixer(const MixerDesc&)`: `MixerDesc { uint32_t busCount; uint32_t maxVoices; uint32_t queueCapacity; }`.
  Allocates every slot and both queues. All buses and the master start at volume 1.
- `bool send(const MixerCommand&)` (game thread): queues a command; false when the queue is full,
  and the command is not queued.
- `bool receive(MixerEvent&)` (game thread): takes the oldest event; false when there is none.
- `void render(std::span<float> output)` (audio thread): `output.size()` is 2 × frame count. Applies
  every queued command in order, then writes the mixed block, overwriting `output`.

**Commands** (`MixerCommand`, a `std::variant` of plain structs):
- `Play { Handle<Voice> voice; SoundSource source; uint32_t bus; uint64_t soundId; uint64_t bankId; float volume; float pitch; float pan; bool looping; int32_t priority; uint32_t maxConcurrent; LimitPolicy onLimit; }`.
  `SoundSource` is either `ResidentSound { const float* frames; uint32_t channels; uint64_t frameCount; }`
  or `StreamBuffer*`. `maxConcurrent` 0 means no limit. `LimitPolicy` is `Ignore`, `StopOldest` or `StopQuietest`.
- `Stop { Handle<Voice> voice; }`, `SetVolume { voice; float }`, `SetPitch { voice; float }`, `SetPan { voice; float }`.
- `SetBusVolume { uint32_t bus; float volume; }`, `SetMasterVolume { float volume; }`.
- `ReleaseBank { uint64_t bankId; }`: ends every voice of that bank at once, then emits `BankReleased`.

**Events** (`MixerEvent`, a `std::variant`):
- `VoiceEnded { Handle<Voice> voice; EndReason reason; }`, `EndReason` = `Finished`, `Stopped`,
  `Stolen`, `Dropped` (never started), `Released` (by `ReleaseBank`).
- `BankReleased { uint64_t bankId; }`: after it, the mixer holds no pointer into that bank.
- `StreamUnderrun { Handle<Voice> voice; }`: once per run of underrun blocks.

**Requirements:**
- A command naming a voice the mixer doesn't hold is ignored.
- `Play`, in order:
  1. If `maxConcurrent` > 0 and that many voices of `soundId` are playing: `Ignore` drops the new
     play; `StopOldest` ends the oldest of them (`Stolen`); `StopQuietest` ends the quietest of
     them, oldest on a tie (`Stolen`).
  2. If no slot is free: the quietest voice whose priority ≤ the new one's ends (`Stolen`),
     oldest on a tie; if there is none, the new play is dropped.
  3. A dropped play emits `VoiceEnded { Dropped }` and starts nothing.
  4. Otherwise the voice starts this block, its gain ramping from 0 to its volume.
- A resident voice that reaches its last frame ends with `Finished`, unless looping, when it
  continues from frame 0 with no gap.
- A streamed voice reads the frames its `StreamBuffer` has. When it has too few, the rest of the
  block is silence and the voice keeps its place; when the buffer is marked ended and drained,
  the voice ends with `Finished`.
- Every voice that ends emits exactly one `VoiceEnded`.
- When the event queue is full, `render` drops the event, and counts drops in
  `droppedEvents()` (game thread reads it).

**Acceptance:**
- One mono voice of constant 0.5, volume 1, pan 0, bus and master 1: after the ramp, each output
  sample is 0.5 · cos(π/4) ≈ 0.35355.
- A resident sound of 100 frames, not looping, rendered in blocks of 64: the voice ends with
  `Finished` in the second block, and that block's frames 36–63 are 0.
- `maxConcurrent` 1, `Ignore`: a second `Play` of the same `soundId` emits `Dropped` for it, and the
  first keeps playing.
- `maxConcurrent` 2, `StopOldest`: a third play stops the first (`Stolen`); the second and third play.
- `maxVoices` 2, both playing at priority 0: a priority 1 play steals the quieter; a priority −1
  play is `Dropped`.
- `SetVolume` from 1 to 0 on a constant 1.0 mono source: the voice's level falls linearly to 0 over
  `rampFrames` frames, then stays 0.
- `Stop`: the voice ramps to silence over `rampFrames` frames, then emits `VoiceEnded { Stopped }`.
- `ReleaseBank`: every voice of that bank emits `Released`, then one `BankReleased`, in that order.
- Pitch 2 on a 100-frame resident sound: the voice ends after 50 output frames.
- An empty `StreamBuffer` gives a silent block and one `StreamUnderrun`; refilled, the voice
  plays, and a later underrun emits another.

### StreamBuffer  (source/mixer/stream_buffer.h, source/mixer/stream_buffer.cpp)

A fixed-capacity lock-free ring of interleaved 48 kHz float frames, with one writer thread and one
reader thread, and an end-of-stream mark. It owns its storage.

**Interface:**
- `StreamBuffer(uint32_t channels, uint32_t capacityFrames)`.
- Writer: `uint32_t writableFrames() const`, `uint32_t write(std::span<const float>)` (whole
  frames; returns frames written), `void markEnded()`.
- Reader: `uint32_t read(std::span<float>)` (whole frames; returns frames read), `bool ended() const`
  (marked ended and empty), `void reset()` is not offered: a buffer serves one stream.
- `uint32_t channels() const`, `uint32_t capacityFrames() const`.

**Requirements:**
- Read and write never block, allocate or lock; they synchronise with acquire/release atomics only.
- Frames are read in the order written, none lost or repeated, with any interleaving of the two threads.

**Acceptance:**
- Capacity 8: writing 10 frames writes 8; reading 5 then writing 5 writes 5; reading 8 returns the
  frames in order.
- A writer and a reader on two threads moving 1 000 000 frames see every frame once, in order.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| `rampFrames` (gain ramp length) | 32–2048 frames | 256 (≈5 ms) | |
| `pitchMin` | 0.1–1 | 0.25 | |
| `pitchMax` | 1–8 | 4 | |

## Build

**Milestone:** [First sounds](README.md)

**Read first:** `CMakeLists.txt`, `cmake/dependencies.cmake`, ngen_core's `include/ngen/handle.h`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| CMakeLists.txt (the `ngen_audio` library target from `source/`, `ngen_audio_tests` from `tests/`, linked to ngen_core and GoogleTest) | modify | config |
| source/mixer/mixer.h, mixer.cpp | create | code |
| source/mixer/stream_buffer.h, stream_buffer.cpp | create | code |
| include/ngen/audio/types.h (`Voice` tag, `LimitPolicy`) | create | code |
| tests/mixer/… | create | code |

**Fixed:** the interface above; `Voice` is the handle tag in `include/ngen/audio/types.h`
(namespace `ngen::audio`), alongside `LimitPolicy`, since the public API uses both. Each created
file opens with `// Spec: audio-mixer. Behaviour changes go through it.`
**Free:** internal queue implementation (a fixed-size SPSC ring), the order of voices in a block,
file split inside `source/mixer/`, the tests.
**Guardrails:** `render` holds no `std::function`, `std::vector` growth or `new`; the queues and
slots are sized in the constructor. Commands are applied before mixing, so a `Play` and a `Stop`
sent before one `render` both take effect in it.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test; the
  Windows checks pass (macOS checked when work moves there).
- *Human check:* none: the mixer has no output of its own; the milestone check hears it.

**Delegation:** deep implementer, full review. Lock-free queues and real-time code on two threads.
