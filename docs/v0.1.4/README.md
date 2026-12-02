# PEPEPOW Miner v0.1.4 Desktop Alpha

**Baseline:** main `1c4cd84ba4b7b709c1c3a6448e19b72d88d515d2` (2026-12-02, Asia/Taipei). PR #79 integrated the opt-in persistent CUDA child and deadline/cancellation fixes. PRs #80–#81 preserve paired-profile and RTX 3060 native validation records. ADR-0001 remains Proposed; formal G0–G5 and Distribution License Compliance status are unchanged.

## Persistent CUDA implementation

The CUDA helper reuses one device context, bounded device buffers and timing events across requests. Its one-entry matrix cache uses the normalized full header, algorithm/build identity, and device identity; work remains immutable and generation-fenced. Cancellation is bounded at a batch boundary, stale results are discarded, and every candidate passes helper-side and parent-side full 32-byte pinned-Core CPU verification. One-shot remains the default.

Merged-main evidence includes Windows native Release CTest 14/14, RTX 3060 focused CUDA CTest 9/9, 10,005 complete 32-byte digest comparisons, one-shot and persistent localhost loopbacks, and retained Windows UCRT64/WSL GPU-free IPC/lifecycle tests 9/9 each. The [native validation report](../VALIDATION_EVIDENCE/G4/persistent-cuda-native-final-2026-12-02.md) and [paired profiles](../VALIDATION_EVIDENCE/G4/persistent-cuda-main-paired-2026-12-02.md) provide the exact toolchain, source, workload, and measurement limits. The two paired localhost profiles observed whole-session rates near 2,216 H/s one-shot and 4,027 H/s persistent for that workload; they do not establish a general speedup.

## Desktop Alpha candidate

The current Desktop Alpha candidate adds a manual CUDA engine-mode selector and explicit CLI mode argument, with one-shot selected by default. It displays the selected engine and the persistent matrix-cache hit/miss state, preserves settings, supports English and Traditional Chinese, and does not silently change backend. Local Windows GUI CTest passed 30/30, including GPU-free fake-CLI sessions for persistent selection and cache diagnostics in both languages.

The candidate also adds test-only CUDA allocation/event failure hooks. A Windows RTX 3060 Release run injected failure at all nine device-buffer and both event initialization points and verified partial cleanup counters (11/11); the persistent search/cache KAT test passed 1/1 with injection disabled. These focused regressions do not replace the separately recorded full parity corpus.

## Remaining v0.1.4 work

- The detached [Windows stability launcher](../../tools/windows/Start-PersistentCudaStability.ps1) and profiler now emit flushed event JSONL, 30-second heartbeat/checkpoint records, parent/descendant resource samples, cache counters and post-exit cleanup evidence. A 5-second RTX 3060 persistent smoke observed 41 cache hits/1 miss and zero remaining descendants; it is a runner pilot only. Complete the 10–30 minute localhost persistent session. The runner continues independently of the Codex turn.
- Characterize repeated start/search/cancel/stop, child crash/restart, context/buffer/event teardown, and process/thread/RSS/VRAM recovery. If WDDM cannot provide process-attributed VRAM, record it as unavailable; do not substitute device-wide usage.
- GUI mock/localhost regression passed 30/30. Complete native Release dependency closure, build/source provenance, SHA-256 manifest, package-specific license review, and relocated restricted-PATH smoke tests before preparing an Owner private bundle.
- Keep the historical 24-hour WSL CPU soak **INCOMPLETE**. Any 24-hour stability run is reserved for the final acceptance stage with an independent supervisor, heartbeat, checkpoints, and abnormal-exit evidence.

No public binary or Release is authorized. Do not connect to a production pool, change GPU clocks/power, modify HooHash FP64/OpenLibm semantics, change acceptance gates, or change ADR-0001 from Proposed. v0.1.5 performance work remains deferred to Research 05 after the v0.1.4 private candidate is complete.

## References

- [ADR-0001: Persistent CUDA Engine Process](../adr/0001-persistent-cuda-engine.md)
- [Research 04–07 integration decisions and evidence limits](../RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review)
- [Acceptance matrix](../ACCEPTANCE_MATRIX.md)
- [Benchmark protocol](../BENCHMARK_PROTOCOL.md)
- [Third-party notices and distribution status](../../THIRD_PARTY_NOTICES.md)
