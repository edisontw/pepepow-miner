# Persistent CUDA review follow-up

**Recorded:** 2026-12-02 (Asia/Taipei)
**Base main:** `4b825db66d44db60f998649e6e35776a00aadb92`
**Source code head:** `ca0e645866ba5540524aed6f2b3f214f4639e5ca`
**Candidate PR:** [#79](https://github.com/edisontw/pepepow-miner/pull/79)

## Review fixes

- The child now publishes a terminal search frame and retires the active request while holding the shared state mutex. The input thread cannot classify a request sent after the parent reads the terminal frame as busy.
- The parent requests stop on the cancellation watcher and joins it before any result branch can reset the persistent session. A fake-child regression returns an engine error while the watcher is waiting for its delayed cancel acknowledgement.
- The localhost profiler accepts and validates `--cuda-process-guard PATH` for POSIX persistent runs, forwards it to the miner, and rejects the option in unsupported modes. One-shot remains unchanged.

## Validation

| Check | Result |
| --- | ---: |
| Windows MSVC 19.44 GPU-free IPC/lifecycle Debug build and CTest | 9/9 PASS |
| Windows UCRT64 GPU-free IPC/lifecycle Release build and CTest | 9/9 PASS |
| WSL Ubuntu GPU-free IPC/lifecycle build and CTest | 9/9 PASS |
| Profiler argument and timing collector test | PASS |
| CUDA helper Release build, CUDA Toolkit 13.3.1 / nvcc 13.3.73, MSVC 19.44, RTX 3060 target sm_86 | PASS |
| RTX 3060 bounded-search/full digest recheck CTest | PASS |
| RTX 3060 persistent cache/lifecycle CTest, including 16 immediate sequential requests | PASS |
| RTX 3060 full pinned-Core digest parity CTest | PASS |

The three RTX 3060 CUDA CTests passed 3/3 after configuring the helper build identity from the source code head above. CUDA compilation reported non-fatal Toolkit header codepage warnings, the Toolkit's deprecated `--cudart shared` notice, and an unused accessor warning. No compiler bypass or CUDA arithmetic change was used.

The IPC/lifecycle checks cover the request-completion handoff and cancellation-watcher/session-reset regression through deterministic fake children. WSL emitted shared-mount clock-skew warnings during incremental build; all nine tests passed.

## Native miner loopback after review fixes

Rebuilt `pepepow-live-miner` from the source code head above and reran the native RTX 3060 Stratum mock in one-shot and persistent modes. Both modes returned nonce `00000000` with digest `b40d446bfa316d0dfe903e3e793c203c8a5459db275ef07ff671499fd8941a9c`; the independent pinned-Core recheck matched all 32 bytes. Each run processed 128 hashes, received one mocked local-share acceptance, and had zero rejected shares, pool errors, or stale candidates.

The persistent run reported 128 helper-side full-digest rechecks and an 81 µs parent-side recheck. Its one-request telemetry recorded a matrix miss, 22,740 µs helper recheck wall time, and orderly teardown. These are single-run observations, not benchmark estimates. Raw outputs: [one-shot summary](persistent-cuda-native-miner-review-followup-2026-12-02/one-shot/summary.json), [one-shot events](persistent-cuda-native-miner-review-followup-2026-12-02/one-shot/events.jsonl), [persistent summary](persistent-cuda-native-miner-review-followup-2026-12-02/persistent/summary.json), [persistent events](persistent-cuda-native-miner-review-followup-2026-12-02/persistent/events.jsonl).

These focused follow-up tests do not alter G0–G5 acceptance gates, restart the 24-hour soak, or imply public-pool validation or binary distribution.
