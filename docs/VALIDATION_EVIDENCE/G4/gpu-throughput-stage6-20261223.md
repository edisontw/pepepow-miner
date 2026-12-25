# GPU throughput stage 6 Q22 and Q24 decision

## Decision

Do not promote raw Q22 or Q24. The retained R08 screening recorded 30 and
five full-digest mismatches respectively. Each variant missed one positive at
both the 4-bit and 8-bit targets. The measured raw variants have no evidence
of a useful advantage over the exact FP64 lookup and zero-skip path.
No new GPU workload was run for this decision.

The historical results are in the R08 GPU report at commit
`d41db20a67ddb5861c33f5a07fbb4ccc67cf6d66`, path
`docs/research/evidence/r08/cuda-sm86-mixed-precision-2026-12-11/README.md`.
The reported paired deltas against strict FP64 were +0.587% for Q22 with
lookup, +0.469% for Q24 with lookup, and +4.055% for exact FP64 lookup with
zero skip. The adaptive Q22/Q28 fallback reported −46.887%. These are
separate screening comparisons with differing executable identities and
workload boundaries. They do not measure a guarded Q22 or Q24 implementation
against the current exact candidate.

## Conditional proposal

If later evidence supports a cheaper implementation, a separately selectable
research variant could use `S = 2^p` and `M = 1024 S` for `p = 22` or
`p = 24`. The [stage 5 bound](gpu-throughput-stage5-20261223.md)
extends under the same binary64 term and range assumptions. Rounding a term
contributes at most half a tick and strict addition contributes at most
`2^(p−31)` ticks. One tick per nonzero nibble remains conservative for both
precisions. The maximum term increment and modular sum fit in unsigned
64-bit arithmetic.

Check the whole selector interval before every branch, including the
previous row's final selector. Reject possible modulo crossings, threshold
crossings and row integer crossings. Reject nonfinite, negative or out-of-range
terms and any nonzero contribution from a zero nibble. Recompute each rejected
nonce with the strict implementation before target filtering. A bounded batch
must retain every rejected nonce and fail closed on capacity or execution
errors. CPU verification of returned candidates alone cannot recover a
candidate discarded by an approximate filter.

## Cost and stopping rule

Let `E` be exact cost per nonce, `G` the guarded pass cost, `F` the additional
strict recomputation cost per rejected nonce, and `f` the rejected fraction.
The expected cost is `G + fF` before any additional batch or transfer costs.
For a 3% throughput improvement over an exact reference, the total must be
at most `E / 1.03`. If `F = E`, the necessary condition is
`G/E + f ≤ 0.970874`. Additional overhead makes the condition stricter.
At the worst case `f = 1`, a positive-cost guarded pass cannot improve on
that reference. No measured `G`, `F` or guarded Q22/Q24 rejection rate is
available. The Q28 rejection rate cannot establish either lower-precision rate.

The historical screening and the unmeasured guard cost do not justify
implementing or promoting this variant now. Reconsider only with evidence of
reduced total work. Any future test must check full digests and target recall,
include fallback and resource costs, and meet the stage 2 and 3 criteria
under a separately agreed GPU budget.
