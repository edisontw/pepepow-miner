# Persistent CUDA RTX 3060 bounded validation and paired profile

**Recorded:** 2026-12-02 (Asia/Taipei)
**Main:** `4b825db66d44db60f998649e6e35776a00aadb92` (PR #78 merge commit)
**Candidate:** `f5ae27fee1fb22db0ab53630993eaac2bc93d8cd` on `codex/v014-persistent-cuda-child-20261201`
**Scope:** Local build, localhost-only fixtures, and owner-machine RTX 3060 checks. No public pool was contacted.

## Build environment and test results

- Windows 11 Pro, build 10.0.26300; AMD Ryzen 5 7600X; NVIDIA GeForce RTX 3060, compute capability 8.6, driver 610.88, 12,288 MiB reported device memory.
- CUDA helper Release build: CUDA Toolkit 13.3.1 / nvcc 13.3.73 with MSVC 19.44.35230 (VS Build Tools 17.14.60). The system Toolkit include tree was incomplete; a matching complete local 13.3.1 overlay supplied the missing header. No global PATH change, driver update, mixed-version headers, or unsupported compiler bypass was used.
- Live miner Release build: MSYS2 UCRT64 GCC 16.2, CMake 3.31.6. The UCRT64 bin directory was added only to individual process PATH values when required.
- Windows UCRT64 GPU-free IPC/cache/lifecycle CTest: **9/9 passed**.
- Windows native miner CTest: **14/14 passed**.
- CUDA helper CTest, including full pinned-Core digest parity and persistent cache contract: **9/9 passed**.
- Profiler Python tests and bytecode compilation: passed.
- The CUDA persistent test on the RTX 3060 passed the fixed KAT, complete 32-byte digest checks, repeated requests, matrix cache hit/miss and header invalidation, bounded cancellation, nonce boundary and child cleanup. The pinned-Core check and parent full-digest verifier both ran for returned candidates.
- Direct same-child requests recorded cache outcomes `miss, hit, miss, hit, miss`. The target is deliberately not part of the matrix key; changing the target did not rebuild the matrix. Header/job identity changes caused misses.
- `UINT32_MAX` nonce search passed; a range that would wrap beyond it was rejected and the child exited. GPU-free adapter tests cover generation fencing and crash cleanup.
- One real-GPU cancellation sample used batch size 128: cancel frame write 57.7 µs, write-to-ack 118.2 µs, write-to-terminal result 10,922.4 µs; 2,432 of 10,000,000 requested nonces were processed, at a batch boundary. This is one sample, not a latency distribution.
- RAII cleanup is implemented for partial buffer/event allocation failure and deterministic release; the CUDA allocator failure path was source-reviewed but not fault-injected on hardware. Process-specific VRAM/handle reclamation was not measured.

## Paired localhost profile

The one-shot run was followed immediately by the persistent run. Both used the same source commit, miner/helper/oracle binaries, profiler, deterministic high-difficulty localhost fixture, 512 nonces per request, batch size 128, one worker, host, driver and CUDA runtime. Each profile requested 12 seconds. Both produced zero candidates, accepted/rejected shares, invalid shares, or pool errors. The persistent process reused its child across requests. This is one short pair, with fixed run order and no separately controlled cold/warm series.

| Measure | One-shot | Persistent |
| --- | ---: | ---: |
| Hashes / miner elapsed time | 26,752 / 12.353 s | 49,152 / 12.383 s |
| Whole-session rate (hashes ÷ miner elapsed timer) | 2,165.60 H/s | 3,969.33 H/s |
| Active-search rate | 5,013.83 H/s (53 samples) | **Unavailable**; protocol does not expose persistent active intervals |
| Search metric samples | 53 | 96 |
| Child startup | median 3,610 µs; p95 4,277 µs (53 per-request children) | 75,669 µs once (one sample, startup through protocol-ready) |
| Child wait | median 215,563 µs; p95 217,210 µs (53) | median 103,008 µs; p95 104,209 µs (96) |
| CUDA process wall per request | median 220,365 µs; p95 221,993 µs (53) | median 112,049 µs; p95 112,879 µs (96) |
| Observed device-wide peak memory | 896 MiB (12 one-second samples) | 896 MiB (12 one-second samples) |

One-shot lifecycle distributions (median / nearest-rank p95, microseconds):

| Component | Median / p95 | Samples |
| --- | ---: | ---: |
| Device discovery | 16,452 / 17,564 | 53 |
| Context selection/initialization call | 43,672 / 50,934 | 53 |
| Bounded buffer allocation | 101 / 120 | 53 |
| Explicit buffer cleanup | 163 / 260 | 53 |
| CUDA timing event creation | 12 / 16 | 53 |
| CUDA timing event destruction | 2 / 6 | 53 |
| Matrix preparation (CUDA event) | 1,649 / 1,798 | 53 |
| Search kernel interval (CUDA events) | 102,040 / 103,731 | 53 |
| Host-to-device copy (host wall) | 211 / 258 | 53 |
| Device-to-host copy (host wall) | 102,062 / 103,777 | 53 |

The one-shot intervals are not mutually exclusive: matrix CUDA events are nested in host preparation; device-to-host wall can include waiting for queued GPU work; child wait encloses IPC and CUDA work. Do not add these values into an exclusive total.

Persistent profiling currently exposes child startup, child wait and process wall, but not separate persistent context/buffer/event initialization or release, per-request matrix/cache timing, kernel events, helper/parent candidate verification duration, or frame write/read overhead. Child wait encloses IPC, child scheduling and GPU execution, so it is not an IPC-only measure. This profile produced no candidates, so it does not time either CPU verification layer. Correctness tests independently exercised both full-digest verification layers.

The memory figures are `nvidia-smi` device-wide observations and include the baseline and any other GPU processes; they are not process-attributed VRAM. They are not a persistent-process peak allocation measurement. No clocks or power limits were changed.

## Later telemetry follow-up

The limits above describe the earlier `f5ae27f` measurement. Persistent startup/request/IPC/teardown timing and the two-pair RTX 3060 validation were added later at candidate `6c6bbbb58070aea078f98eb830bbe86d74f184de`; see [persistent CUDA telemetry validation](persistent-cuda-rtx3060-telemetry-validation-2026-12-02.md). The original profiles remain historical evidence for that earlier source and are not the current paired measurements.

These results document one short pair only. The observed whole-session rates do not establish a speedup or a performance target. A controlled cold/warm series and persistent component instrumentation remain follow-up work.

## Provenance

- Source revision: `f5ae27fee1fb22db0ab53630993eaac2bc93d8cd`.
- Miner SHA-256: `d39309521f3b45ee6994a57fc9ef458291262f2c432431eb3906ddc19999d279`.
- CUDA helper SHA-256: `875c546261e3d2a31e2fd20378546e60611dbe7d2e6fd1a7344f2ea2302367dd`.
- Pinned-Core oracle SHA-256: `a4d4676a0b9e8624e0ed4c7b254d961febc675be5fb63cf8dd7c7ef1ffdebc77`.
- Profiler SHA-256: `711663200789afa840cb18b4e2c9902d1dd24107f04c660eabe0f3d250f1a4c4`.
- Fixture SHA-256: `9efd5114ad711e83e62b2d30f4662de511f7afa055125f8fd5b934277d3762c5`.
- One-shot profile began `2026-12-01T18:22:27Z`; persistent profile began `2026-12-01T18:22:39Z`.
- Raw profiles: [one-shot](persistent-cuda-rtx3060-paired-2026-12-02-one-shot.json), [persistent](persistent-cuda-rtx3060-paired-2026-12-02-persistent.json). Real-GPU request, cache and cancellation record: [persistent CUDA search evidence](persistent-cuda-rtx3060-search-2026-12-02.json); nonce wrap rejection: [invalid range evidence](persistent-cuda-rtx3060-invalid-nonce-range-2026-12-02.txt).

PR #78 is integrated as main `4b825db66d44db60f998649e6e35776a00aadb92`; its reviewed exact head passed 9/9 checks. This validation does not change G0–G5, Distribution License Compliance, ADR-0001 Proposed status, or the incomplete 24-hour soak record.
