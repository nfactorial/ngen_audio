# Worker — Spec

> - **Template:** v1 · **ID:** audio-worker
> - **Status:** ready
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
- Between jobs, and every `refillInterval` while idle, the worker calls `refill()` on every
  registered `Refillable`.
- Destroying the worker stops the thread after the job in progress; jobs not yet started are
  discarded and their completions never run.

## Modules and interfaces

### Worker  (source/worker/worker.h, source/worker/worker.cpp)

Owns the thread, the pending jobs, the finished completions and the set of registered refillables.

**Interface:**
- `static std::expected<std::unique_ptr<Worker>, Error> create()`: starts the thread.
- `void submit(std::function<void()> work, std::function<void()> onDone)`: `work` runs on the
  worker; `onDone` then runs on the game thread, in the next `runCompleted`.
- `void runCompleted()`: runs every finished job's `onDone`, in submission order.
- `void addRefillable(Refillable&)`, `void removeRefillable(Refillable&)`: once `removeRefillable`
  returns, the worker is not inside, and will not enter, that object's `refill()`.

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

| Knob | Range | Default | Final |
|---|---|---|---|
| `refillInterval` | 1–50 ms | 10 ms | |

## Build

**Milestone:** [First sounds](README.md)

**Read first:** `CMakeLists.txt`.

**Touchpoints:**

| Path / symbol | Create / modify | Kind |
|---|---|---|
| source/worker/worker.h, worker.cpp, refillable.h | create | code |
| CMakeLists.txt (sources added to `ngen_audio`) | modify | config |
| tests/worker/… | create | code |

**Fixed:** the interface above; each created file opens with
`// Spec: audio-worker. Behaviour changes go through it.`
**Free:** internal structure, the tests (timing-based tests wait on a condition with a generous
timeout, never a fixed sleep as the assertion).
**Guardrails:** `removeRefillable` waits for an in-progress `refill()` of that object to return
before returning.

**Done when:**
- *Agent-checkable:* every requirement and acceptance criterion above is covered by a test; the
  Windows checks pass.
- *Human check:* none: proven by the milestone check.

**Delegation:** deep implementer, full review. Thread lifetime and cross-thread ordering.
