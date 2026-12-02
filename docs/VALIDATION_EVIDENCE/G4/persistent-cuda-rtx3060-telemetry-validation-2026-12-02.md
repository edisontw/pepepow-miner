# Persistent CUDA RTX 3060 telemetry validation

**Recorded:** 2026-12-02 (Asia/Taipei)
**Base main:** `4b825db66d44db60f998649e6e35776a00aadb92` (PR #78 merge)
**Candidate source:** `6c6bbbb58070aea078f98eb830bbe86d74f184de`
**Branch:** `codex/v014-persistent-cuda-child-20261201`
**Scope:** Native Windows build and RTX 3060 execution, deterministic localhost Stratum only. No public pool or binary distribution.

## Delivery

- Added optional version-1 persistent-child timing payloads for startup, request work, parent-observed IPC boundaries, and explicit shutdown cleanup. With no telemetry argument, the child retains the exact prior `ready`, result, and `shutdown_ack` field shapes.
- Persistent GPU state remains owned by `SearchDeviceResources`; its device/context, bounded buffers, CUDA events, and matrix cache remain reusable for the child lifetime. Cache tests cover repeated requests, header/job invalidation, target-only reuse, nonce boundaries, cancellation, and teardown.
- Fixed a real early-candidate protocol defect found by the native miner test. `complete` with candidates may report the processed nonce prefix containing them; candidate-free exhaustion must cover the full request. Each candidate remains bounded to that prefix and passes helper and parent full-digest/target verification.
- Kept one-shot as the default. Persistent mode is opt-in and does not silently fall back.

## Builds and correctness

| Validation | Result |
| --- | ---: |
| Windows UCRT64 GPU-free IPC/lifecycle CTest | 9/9 PASS |
| WSL GPU-free IPC/lifecycle CTest | 9/9 PASS |
| Windows native miner CTest | 14/14 PASS |
| Profiler Python test and Python bytecode compilation | PASS |
| RTX 3060 bounded search, persistent cache/lifecycle, pinned-Core full-digest CTest | 3/3 PASS |
| RTX 3060 device probe | PASS, GeForce RTX 3060, SM 8.6 |
| Physical-GPU Stratum loopback, default one-shot mode | PASS |
| Physical-GPU Stratum loopback, opt-in persistent mode | PASS |

The physical-GPU loopback used one local share at nonce `00000000`, digest `b40d446bfa316d0dfe903e3e793c203c8a5459db275ef07ff671499fd8941a9c`. Both modes produced the same digest, the miner emitted the candidate only after its CPU verification, an independent pinned-Core oracle matched all 32 bytes, and the localhost mock accepted the share. The persistent run reported 128 helper-side verified candidates (22,405 µs total helper recheck), parent-side recheck (57 µs), startup/request/IPC telemetry, and shutdown cleanup (252 µs buffer free, 8 µs event destruction). These are single-request values. Full records: [one-shot summary/events](persistent-cuda-native-miner-loopback-2026-12-02/one-shot/summary.json), [persistent summary/events](persistent-cuda-native-miner-loopback-2026-12-02/persistent/summary.json).

The dedicated persistent-child CTest additionally recorded cache outcomes `miss, hit, miss, hit, miss`: a target-only change reused the matrix, while header/job changes invalidated it. It passed the fixed nonce-6 KAT, the pinned-Core 32-byte digest checks, `UINT32_MAX`, invalid wrap rejection, bounded cancellation, legacy v1 message shapes, clean shutdown, forced child termination, and child reinitialization. The latest raw record is [`persistent-cuda-rtx3060-search-2026-12-02.json`](persistent-cuda-rtx3060-search-2026-12-02.json).

One cancellation sample at batch size 128 processed 2,560 of 10,000,000 requested nonces before cancellation. Frame write was 39.1 µs, cancellation acknowledgement 111.2 µs, and write-to-terminal result 14,472.3 µs. This is one sample, not a latency distribution. After forced child termination, `nvidia-smi` could see the process before termination and not after; WDDM process-memory reporting is not treated as proof of VRAM reclamation.

## Paired localhost profiles

Two 12-second pairs used the same source, miner/helper/oracle/profiler binaries, fixture, host, driver, CUDA runtime, one worker, 512 nonces per request, and CUDA batch size 128. Pair 1 ran one-shot then persistent; pair 2 reversed the order. Every profile had zero accepted/rejected/invalid shares and zero pool errors. The difficulty was intentionally high, so neither profile returned a candidate; CPU digest recheck time is therefore **not measured** in these rate samples. The candidate loopback above independently exercises both CPU verification layers.

| Pair | Mode | Hashes / miner elapsed | Active rate | Whole-session rate | Metric samples |
| --- | --- | ---: | ---: | ---: | ---: |
| 1 | One-shot | 27,136 / 12.3038 s | 5,014.95 H/s | 2,205.50 H/s | 53 |
| 1 | Persistent | 49,664 / 12.3366 s | 5,028.02 H/s | 4,025.74 H/s | 97 |
| 2 | One-shot | 27,136 / 12.3701 s | 5,003.66 H/s | 2,193.67 H/s | 54 |
| 2 | Persistent | 49,664 / 12.3411 s | 5,028.81 H/s | 4,024.29 H/s | 97 |

Rates are the profiler's documented miner-session and active-search metrics, not pool-side rates. These two short pairs document this workload only; they do not establish a persistent speedup, a cold GPU-driver result, or a performance target.

### Component measurements

Each value below is median / nearest-rank p95 in microseconds. One-shot distributions have 53 or 54 samples. Persistent per-request distributions have 97 samples; child startup and shutdown are one observation per profile.

| Component | One-shot, pair 1 / pair 2 | Persistent, pair 1 / pair 2 |
| --- | ---: | ---: |
| Child startup | 3,617 / 4,122; 3,640 / 4,368 (n=53/54) | 84,025; 78,121 (n=1 each) |
| Device discovery | 16,346 / 17,684; 16,310 / 17,188 | 16,827; 16,534 (n=1 each) |
| Context initialization | 44,015 / 52,611; 43,703 / 51,645 | 52,343; 45,968 (n=1 each) |
| Device buffer allocation | 102 / 119; 95 / 124 | 73; 119 (n=1 each) |
| CUDA event creation | 11 / 15; 12 / 16 | 10; 15 (n=1 each) |
| Matrix preparation | 1,651 / 1,809; 1,631.5 / 1,794 | One cache miss at 1,615; one at 1,709; 96 hits per run |
| GPU kernel | 102,060 / 103,789; 102,329.5 / 103,716 | 101,847 / 103,018; 101,831 / 103,041 |
| Host-to-device wall | 213 / 259; 213 / 258 | 38 / 79; 35 / 76 |
| Device-to-host wall | 102,040 / 103,808; 102,348.5 / 103,681 | 102,669 / 103,837; 102,648 / 103,837 |
| Buffer free / event destroy | 132 / 215; 130 / 200 | 235 / 3; 258 / 4 (n=1 each) |
| IPC frame send | Not applicable to file-based one-shot | 37 / 54; 37 / 56 |
| IPC response decode | Not applicable to file-based one-shot | 9 / 11; 9 / 16 |
| IPC terminal response wait | Child wait encloses the whole child request | 103,019 / 104,312; 102,983 / 104,190 |

`terminal_frame_receive_wait_wall_us` contains child scheduling and CUDA execution; it is a response-wait boundary, not pure IPC time. Device-to-host wall may include GPU completion wait. These measurements overlap and must not be summed into an exclusive total. Persistent matrix-preparation medians include cache-hit zero work; the miss counts and single miss timings are reported separately.

The profile sampler observed at most 812 MiB from **device-wide** `nvidia-smi` samples (12 one-second samples per profile). This includes baseline and other GPU processes; it is not process-attributed peak VRAM. Windows process RSS was unavailable. No GPU clocks or power settings were changed.

Raw profiles: [pair 1 one-shot](persistent-cuda-rtx3060-finalpair1-2026-12-02-one-shot.json), [pair 1 persistent](persistent-cuda-rtx3060-finalpair1-2026-12-02-persistent.json), [pair 2 persistent](persistent-cuda-rtx3060-finalpair2-2026-12-02-persistent.json), [pair 2 one-shot](persistent-cuda-rtx3060-finalpair2-2026-12-02-one-shot.json).

## Toolchain and limitations

- Windows 11 build 10.0.26300; AMD Ryzen 5 7600X; RTX 3060, 12 GiB, driver 610.88.
- CUDA Toolkit overlay 13.3.1 / nvcc 13.3.73, runtime 13.3, MSVC 19.44.35230. The system toolkit include tree lacked `include/crt/host_config.h`; a complete matching local overlay supplied the headers and libraries. No mixed-version headers, unsupported compiler bypass, global PATH mutation, or driver update was used.
- Native miner: MSYS2 UCRT64 GCC 16.2 and CMake 3.31.6. WSL reported shared-drive clock-skew warnings during build; its 9/9 tests passed.
- Allocation-failure cleanup is RAII-owned and source-reviewed; CUDA allocation failure was not fault-injected on hardware. Process-specific VRAM and OS handle counts were not measured.
- CUDA build succeeded with vendor-header code-page/deprecation warnings and one unused accessor warning; no compiler bypass was used.

Common profile provenance (SHA-256): miner `4dd77a72f6d30d44a735dc6a50ca5a9ba3a81e032abe6aefcdc59293d7bc1735`, CUDA helper `4fa32ed81d8f4de0da2459b11661b26b5e8f179c6b5e8b53f74c7ba1f4a280f1`, pinned-Core oracle `c8bc07069cd56cf8eb04fe4c29e1902b93ee9bd21bddfc7a40723a2b41ee07e1`, profiler `934e673f6fab9bfa0d3097172b68aabcdb4c4aff7f6ffc0b05aff976edf92bf4`, fixture `9efd5114ad711e83e62b2d30f4662de511f7afa055125f8fd5b934277d3762c5`.

Formal G0–G5 gates, Distribution License Compliance, and ADR-0001 `Proposed` status are unchanged. No 24-hour soak was run; no public pool was contacted; no binary was published.
