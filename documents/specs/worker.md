# Worker — Spec

> - **Template:** v1 · **ID:** audio-worker
> - **Status:** built
> - **Blocked by:** none
> - **Background (not needed to build):** Feature: [ngen_audio](README.md) · Design: none · Technical: none · Inputs: none

## Goal

The worker is ngen_audio's one background thread. It runs jobs handed to it by the game thread,
returning each job's completion to the game thread, and keeps registered streams topped up. It
keeps slow work (decoding, reading a caller's source) off both the game thread and the audio
thread.

## Scope

**In:** the thread, a job queue, completions run on the game thread, and refilling registered streams.
**Out (non-goals):** what a job or a refill does; priorities between jobs; more than one thread.

## Constraints and key decisions

- The worker is used from one game thread. Jobs run one at a time, in the order submitted.
- The game thread and the worker share a mutex and a condition variable; the audio thread never
  touches the worker.
- Between jobs, and every `kRefillInterval` while idle, the worker calls `refill()` on every
  registered `Refillable`.
- A refill pass reaches every refillable registered throughout it: removing one mid-pass never
  makes another miss that pass. A removed entry is nulled and erased at the end of the pass, so
  adding the same object again before then appends a fresh entry.
- Destroying the worker stops the thread after the job or refill in progress; jobs not yet started
  are discarded and their completions never run, and nor do the completions of finished jobs that
  `runCompleted` has not yet run.
- The thread refers to the worker, so the worker is neither copyable nor movable; `create` returns
  it in a `unique_ptr`.
- The caller guarantees that the `work` and `onDone` it submits are callable, that a `Refillable` is
  added at most once and outlives its registration, and that `removeRefillable` is not called from
  inside that object's own `refill()`, which would wait on itself. Calling it from inside a job is
  safe.

## Modules and interfaces

### Worker  (source/worker/worker.h, source/worker/worker.cpp)

Owns the thread, the pending jobs, the finished completions and the set of registered refillables.

**Interface:**
- `[[nodiscard]] static std::expected<std::unique_ptr<Worker>, Error> create()`: starts the thread. It
  never returns an error today: starting a thread fails only by throwing, which ngen doesn't catch.
- `void submit(std::function<void()> work, std::function<void()> onDone)`: `work` runs on the
  worker; `onDone` then runs on the game thread, in the next `runCompleted`.
- `void runCompleted()`: runs every finished job's `onDone`, in submission order, with no lock held,
  so an `onDone` may submit; that job runs later and its `onDone` in a later call.
- `void addRefillable(Refillable&)`, `void removeRefillable(Refillable&)`: once `removeRefillable`
  returns, the worker is not inside, and will not enter, that object's `refill()`. Removing a
  refillable that isn't registered does nothing.

### Refillable  (source/worker/refillable.h)

The contract for something the worker keeps topped up: an abstract class with deleted copies,
a virtual destructor and `virtual void refill() = 0`, called only on the worker thread.

**Requirements:**
- `onDone` runs only inside `runCompleted`, never on the worker thread.
- A refillable is never refilled concurrently with itself.

**Acceptance:**
- Three jobs that each append their number to a list run in order 1, 2, 3; their `onDone`s run in the
  same order, all within one `runCompleted` after the jobs have finished.
- A `Refillable` counting its calls is called repeatedly while registered with no jobs pending, and
  never after `removeRefillable` returns.
- Destroying the worker while a long job runs returns once that job ends; a job submitted behind it
  never runs.

## Tunables

A compile-time constant, `kRefillInterval` in `worker.h`.

| Knob | Range | Default | Final |
|---|---|---|---|
| `kRefillInterval` | 1–50 ms | 10 ms | 10 ms |
