# GPU throughput stage 1 evidence

**Date:** 2026-12-23, Asia/Taipei. **Scope:** local source and artifact inventory.
The starting checkout was clean at `c19b23a51f283a2e14838e1a5c6767344dce3c94`,
matching GitHub `main`. Draft PRs [#87](https://github.com/edisontw/pepepow-miner/pull/87)
and [#88](https://github.com/edisontw/pepepow-miner/pull/88) retain the separate
research heads `604531882d615cd3a7bc260bc6e9fa9a269501a1` and
`d41db20a67ddb5861c33f5a07fbb4ccc67cf6d66`. Their arithmetic changes are not
part of that mainline baseline.

The [machine-readable manifest](gpu-throughput-stage1-20261223.json) records
the baseline source files, scoped index and worktree differences, clean pinned
Core and OpenLibm checkouts, compiler and CMake file identities, OpenLibm archive,
and the R08 corpus inputs. The manifest was captured and verified before the
stage 2 source changes. Its scoped source status includes the new manifest tool.
It is a baseline snapshot, so verifying it against a later modified source tree
correctly fails. Capture a separate candidate manifest before execution.

The R08 template CSV extracted from the research commit matches the reported
`4b2b6763…` hash. The Git blob of its JSON manifest has LF endings and hashes
to `04b014b5…`. Converting those same bytes to CRLF produces the reported
`9b248b04…` hash. The retained input is the Git blob. The expanded schedule and
strict transcript have separate identities in the R08 report. The complete
historical transcript and binaries were not retained with that report.

The [R08 artifact audit](https://github.com/edisontw/pepepow-miner/blob/d41db20a67ddb5861c33f5a07fbb4ccc67cf6d66/docs/research/evidence/r08/cuda-sm86-mixed-precision-2026-12-11/README.md#local-artifact-identity-audit-2026-12-12)
identifies the retained million-case report's device `3a3779a1…` and oracle
`c0ca96c3…`, and the later paired summary's device `2babcd33…` and oracle
`b9e83783…`. The latter summary did not verify binaries before every repetition.
The earlier `4d50675e…` executable and `49ef8c5b…` runner identity remain
unreconciled. The reported +4.055% is a historical screening result. It does
not establish a gain for the current source or a miner session. The separate
mainline [paired profile](persistent-cuda-main-paired-2026-12-02.md) measured
different boundaries and workloads.

The Owner's actual executable identity and pool averaging details remain
unknown. Stage 1 makes no performance claim. The recorded RTX 3060/driver
identity came from a read-only query. WDDM reported other `C+G` clients without
names and 6–13% device utilization during preflight. The Owner authorized at
most 15 minutes of offline GPU work, one workload at a time, with a stop on
other GPU activity. No GPU workload was started during this preflight.

Use `tools/research/gpu_throughput_manifest.py capture` with both dependency
paths and named artifact paths to record each candidate. Run `verify` immediately
before and after each execution. Capture rejects existing output files and dirty
or incorrectly pinned dependency checkouts. Record the actual commands, device,
flags, timings and any failures separately. No live pool, clock changes, release
or formal gate changes are authorized by this record.
