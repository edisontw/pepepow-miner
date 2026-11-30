# ADR-0001: Persistent CUDA Engine Process

- **Status:** Proposed; no implementation is approved by this ADR.
- **Date:** 2026-11-30 (Asia/Taipei)
- **Scope:** v0.1.4 design preparation only. No consensus, HooHash kernel, POOL/SOLO mode, or release-gate change.

## Context

The current CUDA Stratum path calls `search_cuda_with_process` for each bounded search request. Each call starts a CUDA engine child, waits for its result, reads a bounded result file, and cleans up the child. The engine selects a CUDA device, allocates device buffers, prepares the matrix for the immutable header template, processes its bounded nonce range, and checks returned candidates against the CPU oracle. The parent remains responsible for current-job eligibility and submission.

The Windows profile below provides one same-build observation of this design. It is evidence for choosing what to measure next, not a promised improvement target:

| Field | Value |
| --- | --- |
| Profile source | PR #61 source `35cd08b36883bbdd576c2bcd605b72085dbb5416` |
| Profile JSON SHA-256 | `ef42b9915ad93dd32e1122058c58a429be172df4de67bce870993cea40ce86da` |
| Profiler SHA-256 | `405e3a0d90474324e05d07e753dbd0ed0d72275f8e9b0efe2bc87f2c0e9a19c7` |
| Configured miner / CUDA engine / CPU oracle SHA-256 as recorded in the profile JSON | `167376f93e53c0c61797ad7bb8b6e3fd5bb4b848c97ebb5db054a2cc7b57cb6b` / `68ffc5678ec4f5c4f42f0f678031ddb57a37d852c7dfbe9ac4a1c17d1a65b60a` / `0a7df285073a5b06934a44bbdce9c1feffb812bf57bf602955ee0cb7e0e8b877` |
| Host and settings | Windows 11 build 26300, RTX 3060 (sm_86), CUDA 13.3.73, one CPU thread, 512 nonces per search, CUDA batch 128, 10-second localhost-only profile |
| Work | 43 searches, 21,888 hashes, zero accepted/rejected/stale/error events |

Observed median / p95 values were 3.480 / 3.863 ms for CUDA child startup, 217.304 / 218.772 ms for child wait, 221.854 / 223.637 ms for CUDA process wall, 1.663 / 1.751 ms for job preparation, 102.091 / 103.274 ms for GPU kernel timing, 0.229 / 0.257 ms for host-to-device copy, and 102.012 / 103.197 ms for device-to-host copy. The stop-file-to-process-exit interval was 77.924 ms. No candidate reached CPU recheck in this profile, so it provides no CPU-candidate-recheck measurement.

The measured active search rate was 5,011 H/s and whole-session rate was 2,167 H/s. In this profile, active rate divides hashes by measured active search time; whole-session rate divides hashes by the miner session's elapsed timer, including search gaps and session work outside the active interval. It does not use the outer profiler wall window or process lifetime timer. The two rates have different denominators by design. CUDA kernel and device-to-host intervals overlap; worker execution and socket polling also overlap. Do not sum these intervals as exclusive costs. CUDA context initialization, individual allocation costs, and per-request IPC costs were not separately isolated. The 43.2% whole/active ratio describes only this short batch-128 localhost profile. It is not a before/after comparison with the separate v0.1.1 live POOL session or the WSL CPU soak.

The exact profile is in [PR #61 at the profiled source](https://github.com/edisontw/pepepow-miner/blob/35cd08b36883bbdd576c2bcd605b72085dbb5416/docs/VALIDATION_EVIDENCE/G4/desktop-alpha-v013-loopback-cuda-windows-2026-11-30.json) and its [interpretation report](https://github.com/edisontw/pepepow-miner/blob/35cd08b36883bbdd576c2bcd605b72085dbb5416/docs/VALIDATION_EVIDENCE/G4/desktop-alpha-v013-loopback-profiling-windows-2026-11-30.md). PR #61 is integrated in main as `395f3989c641ac26f34ef8088e78c5e3be38b6a2`; these measurements do not change G1–G5 or stability acceptance.

## Proposed design

Keep Stratum, immutable work snapshots, nonce allocation, submission, and share accounting in the existing CLI. Add an optional persistent CUDA child behind the existing search-process boundary. The child owns one CUDA context and fixed-capacity device buffers for its lifetime; it serializes access to the GPU and accepts bounded requests. It does not receive payout credentials, network handles, or authority to submit a share.

### Work and cache identity

- A request carries a protocol version, engine-instance ID, monotonically increasing request ID, connection generation, job generation and ID, the complete 80-byte header, the 32-byte target, nonce start/count, batch size, and deadline.
- The header and target are immutable copies from the CLI's work snapshot. Target changes are request data and do not by themselves identify or invalidate the matrix.
- A matrix cache key includes the complete header template with bytes 76–79 (the 32-bit nonce) set to zero, the HooHash/algorithm profile, and the engine build identity. Device and CUDA-context identity are scoped to the owning engine process. Never key the matrix by job ID alone.
- Cache at most one matrix initially. Invalidate it on template or algorithm change, context reset, device loss, engine restart, or protocol/build incompatibility. A cache hit is an optimization only; it must not alter digest output.
- Validate nonce range arithmetic before dispatch. A request may not wrap the 32-bit wire nonce. Exhaustion and extranonce rollover stay in the existing nonce cursor and Stratum layer.

### Bounded IPC and correlation

- Start with a versioned, length-prefixed UTF-8 JSON protocol on the child standard input/output pipes. Cap each frame at 1 MiB and the number of in-flight requests at one. Do not queue unbounded GPU work.
- Every response repeats engine-instance ID, request ID, connection generation, and job generation. Reject malformed, oversized, duplicate, mismatched, or out-of-order frames as engine errors; never reinterpret them as an empty successful search.
- Keep the command/control reader able to receive cancellation while search work is active. A blocking search loop on the same thread as frame reads would make cancellation ineffective; use a separate bounded reader/control path or equivalent interruptible transport.
- Reserve child stdout exclusively for length-prefixed protocol frames. Send diagnostics to stderr with bounded retention, and treat any malformed stdout bytes as a protocol failure rather than attempting to skip text.
- A successful response reports status, processed nonce count, and a bounded list of `(nonce, full 32-byte digest)` candidates. Bound candidate count by the requested nonce count and batch contract.
- Cancellation names the request ID. The engine checks at bounded batch boundaries, emits one terminal response, and does not publish candidates for a cancelled request. Record cancellation request-to-ack and request-to-process-exit separately.
- The CLI discards any result whose request or work generation is no longer eligible. It repeats the current full CPU digest and target check for every returned GPU candidate before candidate publication or submit. The CPU recheck remains the correctness boundary.

### Lifecycle and failure behavior

- Start the child only after the user explicitly selects CUDA and presses Start. Keep the existing one-shot engine as the default fallback, correctness comparison, and benchmark baseline until persistent mode passes the acceptance plan below.
- On Windows, contain the GUI-started CLI and its descendants with a kill-on-close Job Object. Verify nested-job behavior with the CUDA child's existing process job. Use creation-time job assignment where available; if job setup or assignment fails, fail closed before mining starts. On Linux, use an owned process group/supervisor and verify descendant cleanup natively.
- On cancellation, allow a bounded cooperative interval. If the engine does not respond, terminate its process tree, discard its result, record the stop reason, and do not leave CUDA work running in the background.
- Treat process exit, protocol error, CUDA runtime error, timeout, and device loss as failed requests, never as “no candidates.” Discard the in-flight result and invalidate context/cache. A small, explicit restart budget may restart the selected CUDA engine; if exhausted, stop the mining session with a diagnostic. Do not silently switch CUDA to CPU, POOL to SOLO, or one endpoint to another.
- Keep restart counters, request IDs, frame bytes, diagnostic excerpts, and event history bounded. Diagnostics contain no payout login, private key, seed phrase, full job payload, or unredacted candidate material.

## Prototype and acceptance sequence

1. Define an engine interface and mock transport without CUDA dependencies. Test request/response correlation, one-in-flight backpressure, malformed and oversized frames, delayed response, cancellation at batch boundaries, stale generations, duplicate request IDs, child death, bounded restart, and teardown of the full fake process tree.
2. Preserve a deterministic fixture containing exact header, target, nonce start/count, expected candidate nonce and full digest. Compare persistent and one-shot engines on the same binary inputs; the canonical CPU oracle must independently validate every candidate. Include nonce ranges adjacent to `UINT32_MAX` and job/template changes.
3. Build the opt-in Windows prototype and run focused process lifecycle tests with fake children first. Then run a short, localhost-only RTX 3060 benchmark with the same exact source, build, header, target, nonce ranges, batch size, and device settings for one-shot and persistent engines. No live pool is used.
4. Report paired per-request distributions for process startup, CUDA-context initialization (newly instrumented), matrix cache hit/miss and preparation, kernel execution, transfers, CPU candidate verification, IPC wait, scheduler wait, cancellation, and teardown. Mark overlap explicitly. Report both active and whole-session rates from a shared definition and wall-clock boundary.
5. Require zero digest mismatches, zero stale submissions, clean cooperative and forced process-tree shutdown, bounded memory/IPC, successful restart-after-crash behavior, and a reproducible improvement in the measured whole-session cost before considering persistent mode for default use. No benchmark alone changes G4 or release gates.

## Consequences and open questions

- A persistent child can amortize OS process and CUDA context setup, and can retain one valid matrix across same-template work. It also holds GPU memory/context longer and increases IPC, restart, and job-transition state that must be tested.
- Determine on real hardware whether matrix generation can be reused across distinct nonce ranges without changing the canonical digest path; retain one-shot output as the comparison oracle.
- The exact cancellation bound, restart budget, diagnostic retention, and Linux supervisor implementation remain open until fixture results exist.
- The current profile does not isolate CUDA context creation and has no share or response latency. Do not assign the historic six rejected shares or the live-session whole/active gap to the CUDA child.

## References

- [Current CUDA process wrapper at PR #61 head](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp)
- [CUDA digest stage at PR #61 head](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu)
- [Microsoft `UpdateProcThreadAttribute`](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-updateprocthreadattribute)
- [Microsoft Job Objects](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects)
- [Microsoft `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_basic_limit_information)
