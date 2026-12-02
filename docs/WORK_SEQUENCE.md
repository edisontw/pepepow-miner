# Engineering Work Sequence

**Updated:** 2026-12-02 (Asia/Taipei), observed main `4b825db66d44db60f998649e6e35776a00aadb92`
**Status authority:** [ROADMAP.md](ROADMAP.md) is the only authority for formal G0–G5 and distribution-gate status. This queue records dependencies, not acceptance.

## Current integration boundary

- PR #61 integrated the v0.1.3 reliability candidate from exact head `5ec451290fb8f48c896108a39a879acc47201d74` as merge `395f3989c641ac26f34ef8088e78c5e3be38b6a2`. Its 19/19 exact-head checks and Codex review passed.
- PR #62 integrated documentation-only v0.1.4 preparation as `2dad37c962d73dce45920418248b6f6362a837b4`. ADR-0001 remains Proposed; merging a design document does not adopt its architecture.
- PR #63 integrated the opt-in Python mock IPC protocol reference at exact head `2bd2d1454dd7f22baf22dc633e366cfe04cfd4e5` as merge `dd3a88c65c0e48b06878bf22a426fa4f6ea1fc49`. Windows 11 Python 3.13.17 focused tests passed 20/20; exact-head Windows Server 2022 and Ubuntu 24.04 jobs passed; Codex review reported no major issue. This is not a C++/CUDA engine or HooHash validation.
- PR #64 integrated the Research 04–07 decision and citation cleanup as docs-only merge `85995d13573c817b836f2d6887d3eb2bc110807e`. Exact-head Codex review completed without findings. It had no CI checks or statuses; no CI pass is claimed.
- PR #65 integrated the pool share-target helper as merge `0e01af9e269b19603831d0ab6d32e56b548c8220`. Its 13 exact-head Actions checks and Windows native target tests passed; Codex Review found no issues. The helper preserves the existing conversion and wire-scaling layers.
- PR #66 integrated the C++ `ICudaSearchEngine` boundary and `OneShotCudaSearchEngine` adapter as merge `7f97ed9a3b52b19c685fca04ec3b8d06ac1a8a0f`. The adapter retains process-per-search execution and both CPU full-digest checks; it is not persistent CUDA. Its three exact-head Actions checks, Windows native contract test, and Codex Review passed.
- PR #67 integrated compact JSON serialization for the localhost submit-latency fixture as merge `09054ad9936f838aa7db3532a7d25d9714bd7dcd`. The 100 ms delayed-response fixture passed locally and Codex Review found no issues. No GitHub Actions checks were created; no CI pass is claimed.
- Research reports 04–07 are present from upload commit `cdf6e05eb1d87426505ed0a782cf61fb3de695dc`. Their decisions and citation limits are in the [research integration review](RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review). ADR-0001 remains Proposed.
- PRs #68–#77 are integrated through main `7fa8b87c8dc466e20f9da3d8c646ebf2bdc9659a`. This work includes Windows process-tree containment, deterministic submit-spacing and summary-metric regressions, incomplete-soak evidence, and C++ bounded IPC framing/protocol, process-supervisor and persistent-session foundations. PR #76 merged as `c17dd402cb2a5aff741c1545815c7a2d8543dc5d` and PR #77 as `7fa8b87c8dc466e20f9da3d8c646ebf2bdc9659a`; each had 4/4 exact-head checks and Codex Review without findings.
- PR #78 merged from exact head `38f7665c98e318d8b3baf26d36e5215975cedb96` as `4b825db66d44db60f998649e6e35776a00aadb92`. All 9 exact-head checks passed; Codex Review found no issues and the review thread was resolved. No workflow retry edit was needed.
- The WSL localhost-only 24-hour CPU soak is **INCOMPLETE**. The one-shot checker found no profile JSON, the runner and miner were no longer present, and CPU isolation was released. Preserve provenance and do not restart the soak. See the [incomplete soak evidence](VALIDATION_EVIDENCE/G4/desktop-alpha-v013-loopback-cpu-24h-wsl-incomplete-2026-11-30.md); elapsed time, counters, RSS series, stop latency and cooperative-exit result are unknown. This does not pass G1–G5.
- The Windows P0 process-tree cleanup is integrated as `9a0b47825949645bb534399c448f255cbad85eed`. Its focused Windows native matrix passed 11/11 and the repeated grandchild cleanup test passed 20/20 before integration. The old candidate worktree is preserved as historical evidence; do not repeat these tests absent a relevant change.

## v0.1.3 reliability sequence

1. The localhost-only 24-hour CPU soak is recorded as INCOMPLETE from the one-shot checker and preserved provenance. Do not restart it; it does not pass G1–G5.
2. Windows P0 process-tree containment is integrated. Its focused native matrix passed 11/11 and repeated grandchild cleanup passed 20/20 before integration. Do not repeat absent a relevant change.
3. Keep the Owner checklist/evidence current without changing formal gates. Public distribution remains blocked by the separate license-compliance gate.

## v0.1.4 sequence

1. Research source cleanup and the 04–07 decision matrix are integrated in PR #64. The matrix is advisory and ADR-0001 remains Proposed.
2. The share-target helper, fixed 100 ms response fixture, deterministic submit-spacing fixture and summary-timing precision regression are integrated. Local fixtures cover unknown response outcome, reconnect/generation fencing and duplicate prevention; do not revisit the six historical unknown rejections.
3. The immutable C++ engine interface/one-shot adapter and GPU-free bounded IPC, protocol, process owner and persistent-session foundations are integrated through PR #76/#77. The one-shot engine remains the only default path. WSL TSan remains unavailable in this environment and is not reported as passing.
4. PR #78 integrated one-shot CUDA lifecycle timings through `search_metrics`, separating host steady-clock wall intervals from CUDA-event elapsed time and keeping values unavailable for legacy helpers. The RTX 3060 bounded-search check passed with complete CPU digest recheck; these timings remain diagnostic, not a formal performance gate.
5. Candidate commit `f5ae27fee1fb22db0ab53630993eaac2bc93d8cd` on `codex/v014-persistent-cuda-child-20261201` implements RAII CUDA resources, bounded context/buffer/event reuse, one-entry matrix-cache identity/invalidation, the opt-in persistent stdio child, generation fencing, bounded cancellation, and both full CPU digest checks. One-shot remains the default. Windows UCRT64 IPC/cache/lifecycle CTest passed 9/9; native miner tests passed 14/14; CUDA helper tests passed 9/9. The CUDA helper and live-miner Release builds succeeded. Focused RTX 3060 KAT, complete digest parity, cache, nonce-boundary, cancellation and cleanup checks passed.
6. A short paired localhost profile is recorded in [RTX 3060 bounded validation](VALIDATION_EVIDENCE/G4/persistent-cuda-rtx3060-bounded-validation-2026-12-02.md). It is one fixed-order pair, not a controlled cold/warm series. Persistent kernel/matrix/CPU-verification/frame-IPC distributions and process-attributed VRAM remain unmeasured; the profile reports unknowns as unavailable. Next, add truthful persistent startup/request/teardown timing and cache telemetry, then run a controlled paired cold/warm series under the same host/build/driver/workload. Do not infer speedup from one pair; preserve consensus-sensitive FP64/compiler/OpenLibm behavior.

## Cross-platform and release work

Stage native Linux CLI/compiler, GUI and process-containment validation after the Windows P0 boundary is stable. Do not claim Linux CUDA support without a native compiler/runtime/device run. AMD remains deferred without physical-device evidence. Long-duration stability, Owner GUI acceptance, G1–G5 and Distribution License Compliance remain separate items in [ROADMAP.md](ROADMAP.md) and [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).
