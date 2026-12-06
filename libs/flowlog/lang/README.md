# Flowlog Lang multishot API contract

This specification defines external binding and synchronization through
`bind`, `touch`, and `submit`. It also defines the proposed recording operation
`static_op`. **MUST** identifies a requirement. **MAY** identifies an
implementation choice.

## Execution model

A **loaded instance** owns the state created by its load-time `init`. A
**submission** instantiates the recorded frame graph once. Job handles acquired
for a submission identify that execution of the jobs. The instance may have
several submissions in flight, subject to its scheduling and storage plan.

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
spans submissions. It returns a symbolic `Object<T>`. A slot limit of `N`
authorizes Flowlog to create up to `N` independent instances of `T`. The default
limit is one.

```cpp
Object<T> v = flowlog::static_op(make_resource, 2);
flowlog::op([](T& value) { update(value); }, v);
```

### Recording preconditions

1. `N` is positive and known when the recorded graph is compiled. The factory
   and its inputs must be valid in load-time `init`.
2. Each factory input has a value available in `init`. A compile-time value is
   eligible when Flowlog can prove its value under the language's rules. An
   `init`-constructed input must be ordered before its use. A value obtained
   only by running a frame job or by a later host `bind` is unavailable at load
   time.
3. The factory is valid for any permitted number of invocations. Each invocation
   constructs an owned instance in a distinct C++ object slot. Where overlapping
   use relies on independent backing state, the factory must supply that
   independence or the graph must model the shared state and its dependencies.
4. With `N > 1`, the caller permits any of the materialized instances to be used
   for a submission. Any frame-visible behavior must be valid under that
   selection. A use that requires data from the immediately preceding submission
   needs a single slot or an explicit reference to that previous version.

### Load, submit, and shutdown guarantees

1. **Load.** Flowlog chooses an instance count `K` with `1 ≤ K ≤ N`. It MUST
   invoke the factory once for each materialized slot during `init`. For a
   one-slot declaration this is exactly one invocation per successfully
   initialized loaded instance. `init` completes before frame jobs can use the
   result. Slot replication is achieved by repeated factory construction.
2. **Submit.** Flowlog MUST select a single slot for the symbolic result for each
   submission. Every use of that result in that submission MUST resolve to the
   same slot, including uses by jobs that execute after later submissions have
   been queued. The selected C++ object is the one constructed in `init`, with
   the contents left by earlier uses of that slot.
3. **Reuse.** When two submissions use the same slot, Flowlog MUST order
   conflicting accesses consistently with submission order. In particular, a
   write in a later submission waits for the earlier readers and writers of that
   slot. An earlier reader may continue while a later submission uses a different
   slot with independent backing. A conservative implementation MAY wait for
   all final users of the slot before beginning its next use.
4. **Shutdown.** After the last host uses of the static instances, `shutdown`
   MUST destroy each constructed C++ object exactly once. Destruction order must
   respect modeled ownership dependencies. The instance's code and storage must
   remain available to work that still references them.

Flowlog MAY choose fewer slots than the limit, use a fixed rotation or an
available-slot policy, and group jobs that use the same slot. The selection and
completion dependencies are part of the execution plan. The API guarantees
consistency within a submission and gives Flowlog freedom over the selected slot
and the degree of overlap.

### Examples

```cpp
auto counter = flowlog::static_op([]() noexcept { return 0; }, 1);
flowlog::op([](int& x) noexcept { ++x; }, counter);
flowlog::op([](const int& x) { print(x); }, counter);
```

The counter starts at zero at load time. Successive submissions print `1`, `2`,
`3`, and so on. The increment of a later submission waits for the preceding
submission's read by `print` before writing the shared slot.

A size-dependent buffer can use `static_op` to construct an empty C++ handle
per slot. A per-submit op uses the current extent and replaces the handle only
when its backing buffer needs to change. The per-slot handle is a cache, so
the frame can use any slot after that op prepares it.

### Device use

For an RHI handle, the lifetime of the C++ owner follows host uses. The RHI
retains references needed by queued device execution. If the planner uses a
device allocation for aliasing, its integer `MemoryLifetime` interval MUST
cover the scheduled device accesses that occupy its bytes. Reusing the same
backing bytes across submissions or slots requires ordering the device uses as
well as the host uses. Separate C++ handle instances can still refer to shared
device storage, so the allocation plan must account for the actual backing
storage.

## Scheduling guarantees

Flowlog MUST preserve the dependency obligations above through job coalescing,
operation reordering, slot assignment, and storage reuse. It MAY add
conservative dependencies, use completion joins, and fold constants when the
observable behavior of the declared phases is preserved. `static_op` sets the
factory's phase explicitly. Ordinary per-submit operations can use its result
without changing their own execution phase.
