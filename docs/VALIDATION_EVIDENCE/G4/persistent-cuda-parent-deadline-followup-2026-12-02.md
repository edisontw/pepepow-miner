# Persistent CUDA parent-managed deadline follow-up

**Recorded:** 2026-12-02 (Asia/Taipei)  
**Base main:** `4b825db66d44db60f998649e6e35776a00aadb92`  
**Implementation source head:** `2ed4d69a6ce68bce1d5952a495046888456c8513`  
**Candidate PR:** [#79](https://github.com/edisontw/pepepow-miner/pull/79)

## Review finding and resolution

Codex identified that the CUDA helper's internal 60-second deadline was reported as cancellation for a persistent request. The parent then treated a valid long search as a cancelled job. `runBoundedSearch()` now uses the parent-managed deadline when it owns retained persistent resources and receives the parent cancellation flag. The parent remains responsible for its session deadline and sends cancellation through IPC; the helper observes cancellation at bounded search batch boundaries. One-shot calls retain their existing helper-local timeout.

The GPU-free persistent adapter contract now exercises the deadline policy directly. Invalid one-shot JSON diagnostics include at most 512 bytes of bounded result context, and the native Stratum mock reports miner stdout/stderr when the server-side exchange fails.

## Validation

| Check | Result |
| --- | ---: |
| Windows UCRT64 GPU-free IPC/lifecycle CTest | 9/9 PASS |
| WSL Ubuntu GPU-free IPC/lifecycle CTest | 9/9 PASS |
| Windows UCRT64 native miner Release CTest | 14/14 PASS |
| CUDA helper Release build, nvcc 13.3.73 / CUDA Toolkit 13.3.1 / MSVC 19.44 / sm_86 | PASS |
| RTX 3060 bounded-search and full digest recheck | PASS |
| RTX 3060 persistent cache/lifecycle contract | PASS |
| RTX 3060 full pinned-Core digest parity | PASS |
| RTX 3060 native one-shot Stratum localhost mock | PASS |
| RTX 3060 native persistent Stratum localhost mock | PASS |

The two native loopbacks returned nonce `00000000` and the same full 32-byte digest, `b40d446bfa316d0dfe903e3e793c203c8a5459db275ef07ff671499fd8941a9c`. Each processed 128 hashes, received one localhost mock acceptance, and recorded zero rejects, pool errors, or stale candidates. The persistent test also required helper-side and parent-side full digest checks, startup telemetry, and orderly child teardown. Raw records: [one-shot summary](persistent-cuda-parent-deadline-followup-2026-12-02/one-shot/summary.json), [one-shot events](persistent-cuda-parent-deadline-followup-2026-12-02/one-shot/events.jsonl), [persistent summary](persistent-cuda-parent-deadline-followup-2026-12-02/persistent/summary.json), [persistent events](persistent-cuda-parent-deadline-followup-2026-12-02/persistent/events.jsonl).

The helper build uses a matching local Toolkit 13.3.1 overlay and the supported MSVC 19.44 host compiler. Non-fatal CUDA Toolkit header codepage, deprecated `--cudart shared`, and unused-accessor warnings remain. No compiler bypass or arithmetic change was used.

These bounded checks do not measure a 60-second-plus mining session, constitute a paired benchmark, connect to a public pool, or pass formal G0–G5/G4 acceptance. The 24-hour soak was not restarted. One-shot remains the default; ADR-0001 remains Proposed.
