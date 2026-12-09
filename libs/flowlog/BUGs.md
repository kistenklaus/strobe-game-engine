# Flowlog regression log

| Status | Compiler | Reproduction | Observed failure |
| --- | --- | --- | --- |
| Reproduced | Frontend | `FlowlogHost.MidSubmitDiscardPreservesCurrentValueAndOrdering` | A discard between a static counter's increment and read rotated it across two slots. Six submits produced `1, 1, 2, 2, 3, 3` instead of `1, 2, 3, 4, 5, 6`. |
| Reproduced | Repr | `FlowlogRepr.ConstructsPrvalueDirectlyInResourceStorage` | A returned prvalue was moved into resource storage. The test recorded one move and two destructor calls for a single logical object. |
| Reproduced | Frontend | `FlowlogHost.ReadsCurrentSlotValueBeforeMutation` | `clone(counter)` was hoisted into init after a discard suppressed the logical feedback edge. It kept returning zero even after the slot it should read had advanced. |
| Reproduced | Frontend | `FlowlogHost.RotatingInitializerReadsStateOnEachSlotsFirstSubmit` | Both slots of a static snapshot were initialized at load time. The second slot should have sampled the shared counter on the second submit. |
