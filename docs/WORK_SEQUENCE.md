# Engineering Work Sequence

**Updated:** 2026-12-01 (Asia/Taipei), current main `09054ad9936f838aa7db3532a7d25d9714bd7dcd`
**Status authority:** [ROADMAP.md](ROADMAP.md) is the only authority for formal G0–G5 and distribution-gate status. This queue records dependencies, not acceptance.

## Current integration boundary

- PR #61 integrated the v0.1.3 reliability candidate from exact head `5ec451290fb8f48c896108a39a879acc47201d74` as merge `395f3989c641ac26f34ef8088e78c5e3be38b6a2`. Its 19/19 exact-head checks and Codex review passed.
- PR #62 integrated documentation-only v0.1.4 preparation as `2dad37c962d73dce45920418248b6f6362a837b4`. ADR-0001 remains Proposed; merging a design document does not adopt its architecture.
- PR #63 integrated the opt-in Python mock IPC protocol reference at exact head `2bd2d1454dd7f22baf22dc633e366cfe04cfd4e5` as current main `dd3a88c65c0e48b06878bf22a426fa4f6ea1fc49`. Windows 11 Python 3.13.17 focused tests passed 20/20; exact-head Windows Server 2022 and Ubuntu 24.04 jobs passed; Codex review reported no major issue. This is not a C++/CUDA engine or HooHash validation.
- PR #64 integrated the Research 04–07 decision and citation cleanup as docs-only merge `85995d13573c817b836f2d6887d3eb2bc110807e`. Exact-head Codex review completed without findings. It had no CI checks or statuses; no CI pass is claimed.
- PR #65 integrated the pool share-target helper as merge `0e01af9e269b19603831d0ab6d32e56b548c8220`. Its 13 exact-head Actions checks and Windows native target tests passed; Codex Review found no issues. The helper preserves the existing conversion and wire-scaling layers.
- PR #66 integrated the C++ `ICudaSearchEngine` boundary and `OneShotCudaSearchEngine` adapter as merge `7f97ed9a3b52b19c685fca04ec3b8d06ac1a8a0f`. The adapter retains process-per-search execution and both CPU full-digest checks; it is not persistent CUDA. Its three exact-head Actions checks, Windows native contract test, and Codex Review passed.
- PR #67 integrated compact JSON serialization for the localhost submit-latency fixture as merge `09054ad9936f838aa7db3532a7d25d9714bd7dcd`. The 100 ms delayed-response fixture passed locally and Codex Review found no issues. No GitHub Actions checks were created; no CI pass is claimed.
- Research reports 04–07 are present from upload commit `cdf6e05eb1d87426505ed0a782cf61fb3de695dc`. Their decisions and citation limits are in the [research integration review](RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review). ADR-0001 remains Proposed.
- The WSL localhost-only 24-hour CPU soak remains independent. Its one-shot verifier is scheduled for 2026-12-01 05:00 Asia/Taipei; at this snapshot the task has not run and the result remains PENDING. Do not poll frequently, restart it, or alter its tested worktree/binary. Report its actual result only. It cannot pass G1–G5.
- The GUI process-tree cleanup candidate remains dirty and isolated in its existing worktree. Preserve its edits. Its local draft now recreates the kill-on-close Job Object for each start and fences per-session QProcess callbacks by generation; these edits remain unbuilt and unverified. After the soak window, run the focused native process-tree matrix before treating P0 as accepted or opening its PR.

## v0.1.3 reliability sequence

1. Preserve the soak until its scheduled one-shot verification; record PASS, FAIL, INCOMPLETE or PENDING from actual evidence.
2. Once CPU isolation is no longer required, run the focused Windows GUI process-tree matrix using only fixture CLI/grandchild processes created by each test. Cover creation-time containment, fail-closed setup, handle inheritance, cooperative Stop/Exit, forced GUI exit, early CLI exit, nested jobs, generation-fenced callbacks and startup races. Confirm Linux remains unaffected.
3. After native tests and review pass, open and integrate the independent P0 PR. Keep the existing candidate worktree and unrelated edits intact.
4. Update the Owner checklist/evidence without changing formal gates. Public distribution remains blocked by the separate license-compliance gate.

## v0.1.4 sequence

1. Complete this branch’s research source cleanup and decision matrix; retain examined SHAs, historical evidence, citation gaps and Research 07 reconstruction provenance. The matrix is advisory and does not adopt ADR-0001.
2. The share-target helper is integrated with pinned pool vectors and boundary tests. The fixed 100 ms localhost submit-response case is integrated; existing end-to-end tests cover unanswered submits, reconnect/generation fencing, and duplicate prevention. After CPU isolation is available, complete a deterministic nonzero submit-spacing measurement and any uncovered old-generation/late-response cases. Do not revisit the six historical unknown rejections.
3. The immutable C++ engine interface and one-shot adapter are integrated; one-shot remains selected. After the P0 lifecycle fix and Python mock IPC contract pass applicable review and focused tests, implement the fake persistent child and bounded C++ transport.
4. Instrument CUDA context initialization, allocation/free, matrix preparation, transfer, kernel, CPU checks, child wait, IPC, cancellation and cleanup as distinct possibly overlapping intervals.
5. Add opt-in persistent CUDA only after interface, fake-child and lifecycle tests pass. Keep one-shot CUDA as default, fallback and baseline; initially preserve helper-side and parent-side full CPU digest verification.
6. Compare one-shot/persistent in paired cold/warm RTX 3060 runs using identical host, build, driver and workload. Do not infer speedup across platforms or versions. Keep consensus-sensitive FP64/compiler/OpenLibm behavior unchanged absent full evidence and review.

## Cross-platform and release work

Stage native Linux CLI/compiler, GUI and process-containment validation after the Windows P0 boundary is stable. Do not claim Linux CUDA support without a native compiler/runtime/device run. AMD remains deferred without physical-device evidence. Long-duration stability, Owner GUI acceptance, G1–G5 and Distribution License Compliance remain separate items in [ROADMAP.md](ROADMAP.md) and [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).
