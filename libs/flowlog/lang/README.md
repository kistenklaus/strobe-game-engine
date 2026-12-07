# Flowlog Lang multishot API contract

This specification defines external binding and synchronization through
`bind`, `touch`, and `submit`. It also describes `discard` and the recording
operations `static_op` and `named_static_op`. **MUST** identifies a requirement.
**MAY** identifies an implementation choice.

`end_ctx()` builds the entry and memory plans and passes them to code generation.
The generated dylib runs init on load and exports `bind`, `touch`, `submit`, and
`shutdown`. Call `shutdown(nullptr)` once after all work using the instance has
completed, then unload the dylib.

## Execution model

A **loaded instance** owns its resource storage and job handles. A
**submission** schedules one execution of the recorded frame graph. Its job
handles identify that execution. The instance may have several submissions in
flight, subject to its scheduling and storage plan.

Each call to `submit` queues the jobs in one planned entry and advances to the
following entry. The next call after the final entry starts the repeating cycle
again. Entries before the cycle can schedule one-time construction. Each
scheduled job lists the handle slots it waits on and the slots where it
publishes its new handle.

The caller MUST serialize `bind`, `touch`, and `submit` calls on one loaded
instance and use the same scheduler for all its job handles. Scheduled jobs
may execute concurrently when their dependencies permit it. The caller MUST
keep the instance loaded until all its graph jobs have completed.

In this document, `A → B` means that `B` executes after `A` completes and can
observe its writes. A path of dependencies is sufficient to establish the
same order. The current external synchronization contract covers host jobs.
Ordering device accesses requires a completion that covers the device work
itself.

When submissions share an internal location or reuse a physical storage slot,
Flowlog MUST order conflicting accesses consistently with submission order.
Accesses conflict when they overlap in storage and at least one may write.

## External bindings

An **external** is a logical resource declared with `external<T>(name)`.
External names MUST be unique in the recorded graph. The caller MUST bind each
external once before the first submission. The binding is stable for the
lifetime of the loaded instance.

`bind` copies `size` bytes from `ptr` into the instance's storage for the
external. The caller MUST supply the external's name, a readable representation
of a valid `T` value, and `sizeof(T)` bytes. The byte copy MUST establish a
valid value in that storage. For a pointer external, `ptr` in `BindInfo` points
to the pointer value being copied. The host can change the pointed-to contents
from ordered jobs. The caller MUST keep the referenced storage valid for all
accesses.

Flowlog tracks access by logical resource identity. The caller MUST order
conflicting accesses to overlapping storage bound under different names
unless the graph already orders them. Flowlog operations MUST declare their
actual access to the pointed-to storage, including writes through a pointer
whose value stays the same.

## `touch`

`touch` exchanges one host job handle with the handle stored for a named
external. The host job may read or write the external. The handoff orders that
job with respect to every graph access to the external.

```cpp
struct TouchInfo {
  const char* name;
  JobHandle jid;
};
```

### Preconditions

1. `name` MUST identify a bound external in this instance. The request and
   the null-terminated name MUST be valid for the duration of the call.
   An unknown name is undefined behavior.
2. The input `jid` MUST identify a host job acquired from the instance's
   scheduler. The job MUST still be open to dependency registration.
3. Before the first `submit` and after each `submit`, the caller MUST make at
   most one `touch` call per external before the next submission. To cover
   several host jobs with one call, the registered job's completion MUST imply
   completion of all their accesses. Each access MUST also follow the returned
   prerequisite when one exists.
4. The caller MUST submit the registered host job. The combined host and
   graph dependencies MUST be acyclic.

### Handle exchange

Each external has one stored handle, initialized to `no_job` when the dylib
loads. `touch` stores the incoming handle and writes the previous handle into
`info.jid`. Before the first submission, the returned handle is `no_job`.
After a submission, it is the completion handle for the external in that
submission. The returned job may already have completed.

The caller MUST keep the incoming handle. If `info.jid` is different from
`no_job`, the caller MUST register it as a prerequisite of the host job
before submitting that job.

### Ordering across submissions

Each submission has a logical begin and end for each external. Flowlog MUST
order every graph access to that external after its begin and before its end.

- At submission, the external's begin MUST wait for the handle currently
  stored for that external, if any. This orders the registered host job
  before every graph access in the submission.
- Before `submit` returns, Flowlog MUST publish the external's end-job
  handle into the same slot. Completion of that handle MUST imply that all
  accesses to the external in that submission have completed.
- When there is no intervening `touch`, the next submission uses the previous
  submission's completion as its prerequisite. Consecutive submissions are
  ordered for that external even when both only read it.

This handoff also applies when the recording contains `discard` on the external.

Flowlog MAY place either marker in an existing job when that job provides the
required ordering. If the external has several unordered final users, Flowlog
MAY publish a join job that completes after all of them. Jobs using unrelated
resources can overlap where the graph allows it.

### Example

The graph declares `external<int*>("output")` and writes through the pointer.
The host binds a pointer to its result storage once, then schedules one reader
per submission. `loaded`, `scheduler`, and `submit_info` refer to the same
loaded instance and scheduler.

```cpp
int result = 0;
int* ptr = &result;
flowlog::BindInfo binding{"output", &ptr, sizeof(ptr)};
loaded.get("bind")(&binding);

auto submit = loaded.get("submit");
auto touch = loaded.get("touch");

for (unsigned frame = 0; frame < frame_count; ++frame) {
  submit(&submit_info);

  auto reader = scheduler.acquire();
  flowlog::TouchInfo access{
      "output", std::bit_cast<flowlog::JobHandle>(reader)};
  touch(&access);
  if (access.jid != flowlog::no_job) {
    scheduler.addDependency(reader, std::bit_cast<sync::job_id>(access.jid));
  }
  scheduler.submit(reader, [ptr]() noexcept { consume(*ptr); });
}
```

The graph's end job precedes the reader for that frame. That reader precedes
the next frame's first access to the same output. The host keeps `result`
alive until the last reader and graph job that use it have completed.

## `static_op`

`static_op` records a factory for a Flowlog-owned object with a lifetime that
spans submissions. It returns a symbolic `Object<T>` with one stable slot by
default. A discard at the submit boundary allows Flowlog to materialize multiple
physical slots. Each slot contains an independently constructed C++ object.
`named_static_op(name, factory, args...)` records the same operation with an
explicit name.

### Recording preconditions

1. The factory MUST be valid for each physical slot Flowlog chooses to
   materialize. Where overlapping use relies on independent backing state, the
   factory MUST supply that independence or the graph MUST model the shared
   state and its dependencies.
2. Factory inputs MUST be available when construction runs. A factory can read
   an external or a value produced by a submit job. In that case the slot is
   constructed during submission, with the required dependencies.

### Construction, slot selection, and shutdown

1. **Construction.** Flowlog MUST invoke the factory once per materialized slot
   and order every use of that slot after construction. A pure factory with
   invariant inputs MAY run during `init`. A lazy factory runs in the first
   submission that selects the slot, using that submission's inputs. The object
   remains live for subsequent uses of that slot.
2. **Submit.** All uses of the symbolic object in a submission MUST reference
   the same selected slot. If a loop-carried dependency on the object crosses
   the boundary between two submissions, Flowlog MUST use the same slot for
   both. A discard before the first repeating access or after the last repeating
   access permits rotation. Slots can hold different values if a lazy factory
   reads inputs that change between submissions.
3. **Reuse.** When submissions use the same physical slot, Flowlog MUST order
   conflicting accesses consistently with submission order. It MAY wait for
   all final users of the slot before beginning its next use.
4. **Shutdown.** After the last host uses of the static instances, `shutdown`
   MUST destroy each constructed C++ object exactly once. Destruction order must
   respect modeled ownership dependencies. The instance's code and storage must
   remain available to work that still references them.

### Examples

```cpp
auto counter = flowlog::static_op([]() noexcept { return 0; });
flowlog::op([](int& x) noexcept { ++x; }, counter);
flowlog::op([](const int& x) noexcept { print(x); }, counter);
```

Successive submissions print `1`, `2`, `3`, and so on. The repeating write
keeps the counter in one slot. A later increment waits for the preceding
submission's read by `print` before writing that slot.

A read-only lazy static captures its first value in one slot by default. Add a
discard at the end of the submit to allow rotation. If the input is `10`, `20`,
`30` on successive submissions, a two-slot plan can observe `10`, `20`, `10`
from the static. The third submission reuses the first slot's existing object.

A size-dependent buffer can use `static_op` to construct an empty C++ handle
per slot. A per-submit op uses the current extent and replaces the handle only
when its backing buffer needs to change. The per-slot handle is a cache, so
the frame can use any slot after that op prepares it. Record `discard(handle)`
after the final use to allow rotation between submissions.

### Device use

For an RHI handle, the lifetime of the C++ owner follows host uses. The RHI
retains references needed by queued device execution. If the planner uses a
device allocation for aliasing, its integer `MemoryLifetime` interval MUST
cover the scheduled device accesses that occupy its bytes. Reusing the same
backing bytes across submissions or slots requires ordering the device uses as
well as the host uses. Separate C++ handle instances can still refer to shared
device storage, so the allocation plan must account for the actual backing
storage.

## `discard`

`discard(x)` marks a position in program order for the logical location `x`.
A logical loop-carried dependency on `x` from operation `A` in submit `n` to
operation `B` in submit `n + 1` is cut if a discard follows `A` in submit `n`
or precedes `B` in submit `n + 1`.

The marker affects cross-submit ordering. Same-submit access hazards still
apply, and the marker itself has no memory access. All uses of `x` within a
submission resolve to one slot. Construction and destruction follow the
object's lifetime, and a slot retains the contents left by earlier uses.
When consecutive submissions share a slot, Flowlog MUST still order conflicting
accesses to that slot, including conflicts whose logical dependency was cut.

For conflicting accesses recorded as `A(x); discard(x); B(x);`, `A` still
precedes `B` within each submit. `B` still precedes the next submit's `A`
because the source follows the discard in the current submit and the target
precedes it in the next. A discard after `B` cuts that loop dependency and
permits rotation. For an automatic location constructed each submit, Flowlog
records an implicit discard after its lifetime ends.

## Scheduling guarantees

Flowlog MUST preserve the dependency obligations above through job coalescing,
operation reordering, slot assignment, and storage reuse. It MAY add
conservative dependencies, use completion joins, and fold constants when the
observable behavior of the execution model is preserved.
