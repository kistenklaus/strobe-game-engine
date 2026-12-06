# Flowlog Lang multishot API contract

This specification defines the proposed semantics of the dylib entry points
`read`, `write`, and `modify`, and the recording operation `static_op`. Signatures
and C++ wrappers in the examples are illustrative. **MUST** identifies a
requirement. **MAY** identifies an implementation choice.

## Execution model

A **loaded instance** owns the state created by its load-time `init`. A
**submission** instantiates the recorded frame graph once. Job handles acquired
for a submission identify that execution of the jobs. The instance may have
several submissions in flight, subject to its scheduling and storage plan.

Host calls on one instance have a serial order. A submission observes the
external registrations that precede that call in this order. Jobs from any of
those calls may execute concurrently when their dependencies permit it.

In this document, `A → B` means the execution of `B` is ordered after completion
of `A`. A path of such dependencies is sufficient to establish the same order.
If an access occurs on the device, its completion is the completion of the
device access. Completion of a host job that queued the access only orders the
queuing work. The synchronization implementing an access dependency must
provide the visibility required by the affected resource and execution domains.

## External access modes

An **external** is a named logical resource with a binding established before
its use. The binding is stable for the loaded instance. For a pointer binding,
the declared effects concern the resource reached through that binding. The
host can change the resource's contents through ordered accesses.

The access mode on `read`, `write`, or `modify` describes the **host job supplied
by the caller**. Flowlog jobs have their own access declarations in the recorded
graph. A declaration covers every access that can occur, including conditional
accesses. If two names refer to overlapping storage, the model must represent
their shared resource identity or the caller must order the conflicting uses.

| Entry point | Host job's declared access | Earlier Flowlog accesses the host job must wait for | Later Flowlog accesses that must wait for the host job |
| --- | --- | --- | --- |
| `read` | May read the current contents. | Writes and modifications. | Writes and modifications. |
| `write` | May write the contents. The write has no input dependency on the previous contents. | Reads, writes, and modifications. | Reads, writes, and modifications. |
| `modify` | May read and write the current contents. | Reads, writes, and modifications. | Reads, writes, and modifications. |

Two accesses conflict when they refer to overlapping storage and at least one
access may write. `write` and `modify` therefore have the same ordering rules.
Their distinction records whether the old contents are an input. An op that
uses the old contents to produce the new contents declares `modify`.

## `read`, `write`, and `modify`

Each call is a single exchange. It registers a host job as a user of the named
external and writes back one prerequisite handle for that host job. The
semantics are the same before the first submission, between submissions, and
after a submission has returned.

```cpp
struct ExternalAccess {
  const char* name;
  JobHandle jid;
};

// Illustrative dylib calls. The request layout is shared by all three.
read(&access);
write(&access);
modify(&access);
```

### Preconditions

1. `name` identifies an external with a valid binding in this instance. The
   request and name storage are valid for the duration of the call.
2. The input `jid` identifies an acquired host job in the scheduler used by the
   instance. The job is still open to dependency registration. Its eventual
   execution conforms to the chosen access mode.
3. If this call replaces a registration for the same external, the caller
   guarantees ordering for any earlier host access that still conflicts with
   future Flowlog work. A sufficient condition is that the replacement job waits
   for that access and its mode covers every relevant conflict of the replaced
   registration. Observing completion of the earlier access before the
   replacement is also sufficient.
4. The caller supplies and submits the host job. The host and Flowlog
   dependencies together must admit an acyclic execution.

### Registration and later submissions

Let `H` be the original value of `jid`. Flowlog MUST record `(H, mode)` as the
current registration for the external before writing the result to `jid`.
Each external has one current host registration. A later call for that external
replaces it. A registration stays in effect until it is replaced or the loaded
instance shuts down.

For every subsequent submit that observes the registration, Flowlog MUST order
each conflicting access `F` in that submission after `H`. It MAY satisfy this
by adding dependencies to the earliest conflicting jobs and using existing
paths to cover the rest. The guarantee is `H → F` for every conflicting access.
Registering a job between submissions affects later submissions. Jobs from an
earlier submission retain the dependencies established when that submission was
scheduled.

The overwrite rule concerns host registrations. Flowlog tracks its own accesses
across submissions independently. For conflicting uses of a shared location,
it MUST order the use in the earlier submission before the use in the later
submission. This applies to internal locations and physical slots selected for
reuse. Callers need only register the host work that participates in the
external handoff.

For example, replacing a registered writer with a reader that depends on that
writer is insufficient by itself if a future Flowlog reader could run while
the host writer is still active. The new read registration permits read/read
overlap. The caller can keep a write-capable registration that covers the
writer, or arrange for the writer to finish before the future Flowlog reader.

### Returned dependency

Let `C` be the set of Flowlog accesses from preceding submissions that conflict
with the declared access of `H` to this external. It includes previously
completed accesses. The output `jid` obeys the following rules.

1. If `C` is empty, Flowlog MUST leave `jid` equal to `H`. This includes a call
   before the first submission.
2. Otherwise, Flowlog MUST write a single scheduler handle `P` distinct from
   `H`. Completion of `P` MUST imply completion of every access in `C`. A
   completion that has already occurred satisfies the dependency.
3. If a single final conflicting job's completion covers `C`, Flowlog MUST
   return that job's handle. If several unordered final jobs remain, Flowlog
   MUST return the handle of a noop join job that depends on each of them. A join
   completes after all its prerequisites finish. A device access must be
   represented by a completion handle that covers the device work itself.

The guarantee covers earlier submissions whose relevant accesses are still
outstanding, even when the most recent submission has no corresponding access.
For a host reader, a final writer's handle can be sufficient while earlier
Flowlog readers continue. For a host writer or modifier, the returned handle
must also cover outstanding readers.

**Caller obligation.** Preserve `H`. If the returned handle differs from `H`,
add it as a prerequisite of `H` before submitting `H`. Equality means there is
no dependency to add. In particular, adding `(H, H)` would leave the scheduler
job waiting for its own completion.

```cpp
// Host writes the snapshot before Flowlog consumes it.
JobHandle copy = scheduler.acquire();
ExternalAccess publish{"snapshot", copy};
graph.write(&publish);
if (publish.jid != copy) {
  scheduler.add_dependency(copy, publish.jid);
}
scheduler.submit(copy, copy_snapshot);
graph.submit();

// Returning the snapshot to the pool grants permission to overwrite it.
JobHandle reclaim = scheduler.acquire();
ExternalAccess release{"snapshot", reclaim};
graph.write(&release);
if (release.jid != reclaim) {
  scheduler.add_dependency(reclaim, release.jid);
}
scheduler.submit(reclaim, return_snapshot_to_pool);
```

The reclaim job operates on the snapshot associated with that submission. The
host implementation owns the identity, publication, and pool management of the
snapshot. Flowlog supplies the ordering guarantees at the handoff.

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
