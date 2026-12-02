# PEPEPOW Miner v0.1.4 Desktop Alpha

**Baseline:** main `60fa41c043599162d336b300516865e5494bb085` (2026-12-02, Asia/Taipei). PR #79 integrated the opt-in persistent CUDA child and deadline/cancellation fixes. PRs #80–#81 preserve paired-profile and RTX 3060 native validation records. PR #82 merged the Desktop Alpha engine selector and diagnostics from exact head `05425df2f669349f4f30600392760648a5721a79` after 11/11 exact-head checks and a no-major-issues Codex review. PRs #83–#84 added an input-only Windows Owner bundle preflight and evidence index; a later local review-only bundle candidate is documented below. ADR-0001 remains Proposed; formal G0–G5 and Distribution License Compliance status are unchanged.

## Persistent CUDA implementation

The CUDA helper reuses one device context, bounded device buffers and timing events across requests. Its one-entry matrix cache uses the normalized full header, algorithm/build identity, and device identity; work remains immutable and generation-fenced. Cancellation is bounded at a batch boundary, stale results are discarded, and every candidate passes helper-side and parent-side full 32-byte pinned-Core CPU verification. One-shot remains the default.

Merged-main evidence includes Windows native Release CTest 14/14, RTX 3060 focused CUDA CTest 9/9, 10,005 complete 32-byte digest comparisons, one-shot and persistent localhost loopbacks, and retained Windows UCRT64/WSL GPU-free IPC/lifecycle tests 9/9 each. The [native validation report](../VALIDATION_EVIDENCE/G4/persistent-cuda-native-final-2026-12-02.md) and [paired profiles](../VALIDATION_EVIDENCE/G4/persistent-cuda-main-paired-2026-12-02.md) provide the exact toolchain, source, workload, and measurement limits. The two paired localhost profiles observed whole-session rates near 2,216 H/s one-shot and 4,027 H/s persistent for that workload; they do not establish a general speedup.

## Desktop Alpha candidate

The merged Desktop Alpha candidate adds a manual CUDA engine-mode selector and explicit CLI mode argument, with one-shot selected by default. It displays the selected engine and the persistent matrix-cache hit/miss state, preserves settings, supports English and Traditional Chinese, and does not silently change backend. Local Windows GUI CTest passed 30/30, including GPU-free fake-CLI sessions for persistent selection and cache diagnostics in both languages.

The candidate also adds test-only CUDA allocation/event failure hooks. A Windows RTX 3060 Release run injected failure at all nine device-buffer and both event initialization points and verified partial cleanup counters (11/11); the persistent search/cache KAT test passed 1/1 with injection disabled. These focused regressions do not replace the separately recorded full parity corpus.

## Remaining v0.1.4 work

- The detached [Windows stability launcher](../../tools/windows/Start-PersistentCudaStability.ps1) completed the 10-minute minimum localhost persistent session on an RTX 3060: 4,613 search-metric events, 4,612 cache hits/1 miss, cooperative stop, and confirmed miner/helper descendant cleanup. See the [stability evidence](../VALIDATION_EVIDENCE/G4/persistent-cuda-desktop-alpha-10m-2026-12-02.md). This is stability evidence, not paired benchmark or 24-hour acceptance evidence.
- Focused resource follow-up passed all 9 buffer-allocation and 2 event-creation failure injections, two RTX 3060 persistent-helper contract runs, and 4/4 Windows MSVC parent/session lifecycle tests. It covered partial cleanup, multiple requests/cache outcomes, bounded cancel, hard child termination, bounded fake-child restart, stale discard, and process-tree cleanup. See the [resource-safety evidence](../VALIDATION_EVIDENCE/G4/persistent-cuda-resource-safety-2026-12-02.md). More repeated Desktop Alpha start/search/cancel/stop cycles remain for Owner GUI acceptance; WDDM process-attributed VRAM bytes remain unavailable and are not replaced with device-wide usage.
- GUI mock/localhost regression passed 30/30. A fresh native Release build passed 14/14 CTest, English/Traditional Chinese mock GUI smoke passed, and the rebuilt RTX 3060 persistent cache/KAT contract passed 1/1. The [input preflight report](../VALIDATION_EVIDENCE/G3/windows-v014-owner-input-preflight-2026-12-02.md) records the original five executable hashes and targeted runtime observations. The new [local review-only bundle candidate](../VALIDATION_EVIDENCE/G3/windows-v014-owner-bundle-candidate-2026-12-02.md) has exact runtime dependency closure, OpenLibm link-member maps, per-file source/version/license inventory, SPDX inventory, SHA-256 manifest, restricted-PATH loads, and relocated smoke. It has not been transferred: package-specific Qt licensing/source obligations, custom bzip2/libpng declarations, OpenLibm member notices, and final Owner review remain open.
- Keep the historical 24-hour WSL CPU soak **INCOMPLETE**. Any 24-hour stability run is reserved for the final acceptance stage with an independent supervisor, heartbeat, checkpoints, and abnormal-exit evidence.

No public binary or Release is authorized. Do not connect to a production pool, change GPU clocks/power, modify HooHash FP64/OpenLibm semantics, change acceptance gates, or change ADR-0001 from Proposed. v0.1.5 performance work remains deferred to Research 05 after the v0.1.4 private candidate is complete.

## References

- [ADR-0001: Persistent CUDA Engine Process](../adr/0001-persistent-cuda-engine.md)
- [Research 04–07 integration decisions and evidence limits](../RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review)
- [Acceptance matrix](../ACCEPTANCE_MATRIX.md)
- [Benchmark protocol](../BENCHMARK_PROTOCOL.md)
- [Third-party notices and distribution status](../../THIRD_PARTY_NOTICES.md)
