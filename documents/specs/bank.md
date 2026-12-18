# Sound bank — Spec

> - **Template:** v1 · **ID:** sound-bank
> - **Status:** ready
> - **Blocked by:** [Mixer](mixer.md), [Worker](worker.md)
> - **Background (not needed to build):** Feature: [ngen_audio](README.md) · Design: none · Technical: [audio](../technical/audio.md) · Inputs: none

## Goal

A bank is a group of sounds loaded and freed together. The bank store loads a bank in the
background from the caller's list of entries, decoding resident sounds into memory and setting up
a stream for each streamed sound, all at the mixer's 48 kHz, and keeps the total within a memory
budget. It owns every sound's memory and frees a bank only once the mixer has let go of it.

## Scope

**In:** bank entries and their settings; background decoding of WAV, Ogg Vorbis and MP3 from
memory or a read callback; conversion to 48 kHz float with 1 or 2 channels; the memory budget;
streams for streamed sounds; unloading.
**Out (non-goals):** file paths and file I/O; sharing one source between banks (each load is
new); an archive or bank file format; other formats.

## Constraints and key decisions

- Every sound belongs to a bank; a single sound is a bank of one.
- Decoding uses miniaudio's `ma_decoder` (WAV, MP3, and Ogg Vorbis through stb_vorbis), configured
  to output f32 at 48 000 Hz, keeping 1 or 2 channels and downmixing more than 2 to stereo.
- A resident sound is decoded whole on the worker. A streamed sound keeps its decoder, which the
  worker uses to refill its `StreamBuffer`.
- A streamed sound plays at most one voice at a time: its `maxConcurrent` is 1 whatever the entry
  says, because it has one stream.
- A source is either memory (`std::span<const std::byte>`) or a `ReadCallback` (read and seek
  functions). A resident sound's memory source must stay valid until its bank is ready or
  failed; a streamed sound's source must stay valid until its bank is unloaded.
- The budget counts resident PCM bytes plus each stream's buffer bytes, for every bank loaded or
  loading. A bank that would exceed it fails with `ErrorCode::OutOfMemory`, and frees what it took.
- A looping streamed sound loops in its decoder: at the end it seeks to frame 0 and keeps writing,
  so the stream never ends.
- Unloading never frees memory the mixer may read: it sends `ReleaseBank`, and frees on
  `BankReleased`. When the mixer's command queue is full, the bank stays pending release and
  `retryReleases()` sends it again, until the mixer accepts it.

## Modules and interfaces

### BankStore  (source/bank/bank_store.h, source/bank/bank_store.cpp)

Owns all banks and their sounds, their decoded memory and streams, and the budget. Runs on the
game thread, using the worker for decoding and the mixer for releasing.

**Interface:**
- `BankStore(Worker&, Mixer&, size_t memoryBudget, uint32_t streamBufferFrames)`.
- `std::expected<BankLoad, Error> load(std::span<const BankEntry>)`: validates the entries and
  submits the load; `BankLoad { Handle<Bank> bank; std::vector<Handle<Sound>> sounds; }`, one sound
  per entry, in entry order.
- `std::expected<BankState, Error> state(Handle<Bank>) const`: `Loading` or `Ready`; the load's
  error once it failed; `InvalidArgument` for a null or stale handle.
- `void unload(Handle<Bank>)`: the bank and its sounds' handles are stale at once; a null or stale
  handle is ignored.
- `const SoundInfo* sound(Handle<Sound>) const`: for a sound in a `Ready` bank, its `SoundSource`
  for the mixer, bus, settings, `soundId` and `bankId`; nullptr otherwise.
- `void onBankReleased(uint64_t bankId)`: frees that bank's memory.
- `void retryReleases()`: sends `ReleaseBank` for each bank pending release whose send was
  rejected; called once a frame.

**Public types** (`include/ngen/audio/bank.h`, namespace `ngen::audio`):
- `BankEntry { SoundData source; SoundFormat format; bool streamed = false; BusId bus; float volume = 1; uint32_t maxConcurrent = 0; LimitPolicy onLimit = LimitPolicy::StopOldest; int32_t priority = 0; bool looping = false; }`
- `SoundData` = `std::variant<std::span<const std::byte>, ReadCallback>`;
  `ReadCallback { std::function<size_t(std::span<std::byte>)> read; std::function<bool(uint64_t offset)> seek; }`.
- `SoundFormat` = `Wav`, `OggVorbis`, `Mp3`. `BusId { uint32_t index; }`. `BankState` = `Loading`, `Ready`.
- Handle tags `Bank` and `Sound`.

**Requirements:**
- `load` returns `InvalidArgument`, naming the entry index, for: no entries; an empty memory span;
  a `ReadCallback` missing `read` or `seek`; volume below 0.
- A bank whose decoding fails on any entry fails as a whole, with an error naming the entry and the
  miniaudio call and its result.
- A bank is `Ready` once every resident sound is decoded and every stream has its first buffer
  filled.
- Bus indices are checked by the caller (the device), which knows the bus count.

**Acceptance:**
- A bank of one 44.1 kHz mono WAV of 44 100 frames becomes `Ready` with a resident sound of 48 000
  frames, 1 channel.
- A stereo 48 kHz WAV of 1 000 frames counts 8 000 bytes against the budget; with a budget of
  7 999 bytes its bank fails with `OutOfMemory`, and `state` returns that error.
- After that failure, a bank of a 4 000-byte sound fits a budget of 7 999 bytes.
- A bank with one valid and one corrupt entry fails, naming entry 1.
- `unload` of a `Ready` bank: `state` returns `InvalidArgument` at once; its memory is counted until
  `onBankReleased`, then not.
- `unload` while the mixer's command queue is full: the bank's memory stays counted; once there
  is room, `retryReleases` sends the release, and after `onBankReleased` it is freed.
- `unload` while `Loading`: when the load finishes, its memory is freed and nothing becomes `Ready`.
- A streamed Ogg entry from a `ReadCallback` becomes `Ready` with a stream whose buffer holds its
  first frames; a looping one keeps refilling past its end.

## Tunables

| Knob | Range | Default | Final |
|---|---|---|---|
| `streamBufferFrames` (per stream) | 4 800–96 000 | 24 000 (0.5 s) | |

## Build

**Milestone:** [First sounds](README.md)

**Read first:** `source/mixer/`, `source/worker/`, `cmake/dependencies.cmake`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| cmake/dependencies.cmake (miniaudio, latest 0.11.x tag, and stb_vorbis, by FetchContent) | modify | config |
| source/bank/… (bank store, decoder wrapper, stream refill) | create | code |
| include/ngen/audio/bank.h | create | code |
| tests/bank/… with small test sounds generated in the test (WAV written in code) or committed under tests/data/ | create | code |

**Fixed:** the interface and public types above; the stream for a streamed sound is a
`Refillable` registered with the worker while its bank is loaded. Each created file opens with
`// Spec: sound-bank. Behaviour changes go through it.`
**Free:** internal layout, how decoders are wrapped, how test Ogg and MP3 data is produced (small
committed files are fine).
**Guardrails:** miniaudio types stay in `source/`; the public header includes no miniaudio header.
A stream is removed from the worker before its memory is freed.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test; the
  Windows checks pass.
- *Human check:* none: proven by the milestone check.

**Delegation:** Sonnet implementer, full review. Stated requirements, but shared with the mixer
and worker.
