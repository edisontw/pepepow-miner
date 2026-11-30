# Engineering Work Sequence

**Updated:** 2026-11-30 (Asia/Taipei), current main `dd3a88c65c0e48b06878bf22a426fa4f6ea1fc49`
**Status authority:** [ROADMAP.md](ROADMAP.md) is the only authority for formal G0–G5 and distribution-gate status. This queue records dependencies, not acceptance.

## Current integration boundary

- PR #61 integrated the v0.1.3 reliability candidate from exact head `5ec451290fb8f48c896108a39a879acc47201d74` as merge `395f3989c641ac26f34ef8088e78c5e3be38b6a2`. Its 19/19 exact-head checks and Codex review passed.
- PR #62 integrated documentation-only v0.1.4 preparation as `2dad37c962d73dce45920418248b6f6362a837b4`. ADR-0001 remains Proposed; merging a design document does not adopt its architecture.
- PR #63 integrated the opt-in Python mock IPC protocol reference at exact head `2bd2d1454dd7f22baf22dc633e366cfe04cfd4e5` as current main `dd3a88c65c0e48b06878bf22a426fa4f6ea1fc49`. Windows 11 Python 3.13.17 focused tests passed 20/20; exact-head Windows Server 2022 and Ubuntu 24.04 jobs passed; Codex review reported no major issue. This is not a C++/CUDA engine or HooHash validation.
- Research reports 04–07 are present from upload commit `cdf6e05eb1d87426505ed0a782cf61fb3de695dc`. Their decisions and citation limits are in the [research integration review](RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review). ADR-0001 remains Proposed.
- The WSL localhost-only 24-hour CPU soak remains independent. Preserve its one-shot verifier scheduled for 2026-12-01 05:00 Asia/Taipei; do not poll frequently, restart it, or alter its tested worktree/binary. Report its actual result only. It cannot pass G1–G5.
- The GUI process-tree cleanup candidate remains dirty and isolated in its existing worktree. Preserve its edits. Static review still requires a session-generation fence so an old completion callback cannot close a later session’s Job Object. Avoid CPU-heavy native tests while the soak needs isolation.

## v0.1.3 reliability sequence

1. Preserve the soak until its scheduled one-shot verification; record PASS, FAIL, INCOMPLETE or PENDING from actual evidence.
2. Once CPU isolation is no longer required, run the focused Windows GUI process-tree matrix using only fixture CLI/grandchild processes created by each test. Cover creation-time containment, fail-closed setup, handle inheritance, cooperative Stop/Exit, forced GUI exit, early CLI exit, nested jobs, generation-fenced callbacks and startup races. Confirm Linux remains unaffected.
3. After native tests and review pass, open and integrate the independent P0 PR. Keep the existing candidate worktree and unrelated edits intact.
4. Update the Owner checklist/evidence without changing formal gates. Public distribution remains blocked by the separate license-compliance gate.

## v0.1.4 sequence

1. Complete this branch’s research source cleanup and decision matrix; retain examined SHAs, historical evidence, citation gaps and Research 07 reconstruction provenance. The matrix is advisory and does not adopt ADR-0001.
2. Run the existing deterministic submit-latency fixture when CPU isolation is available. Add only missing cases for schedule wait, delayed/unanswered responses, disconnect/reconnect, old-generation candidates and duplicate prevention. Do not revisit the six historical unknown rejections.
3. After the P0 lifecycle fix and Python mock IPC contract pass applicable review and focused tests, implement a C++ engine interface/one-shot adapter, then a fake persistent child and bounded C++ transport.
4. Instrument CUDA context initialization, allocation/free, matrix preparation, transfer, kernel, CPU checks, child wait, IPC, cancellation and cleanup as distinct possibly overlapping intervals.
5. Add opt-in persistent CUDA only after interface, fake-child and lifecycle tests pass. Keep one-shot CUDA as default, fallback and baseline; initially preserve helper-side and parent-side full CPU digest verification.
6. Compare one-shot/persistent in paired cold/warm RTX 3060 runs using identical host, build, driver and workload. Do not infer speedup across platforms or versions. Keep consensus-sensitive FP64/compiler/OpenLibm behavior unchanged absent full evidence and review.

## Cross-platform and release work

Stage native Linux CLI/compiler, GUI and process-containment validation after the Windows P0 boundary is stable. Do not claim Linux CUDA support without a native compiler/runtime/device run. AMD remains deferred without physical-device evidence. Long-duration stability, Owner GUI acceptance, G1–G5 and Distribution License Compliance remain separate items in [ROADMAP.md](ROADMAP.md) and [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).
