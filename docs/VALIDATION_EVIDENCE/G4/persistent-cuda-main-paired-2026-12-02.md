# Persistent CUDA RTX 3060 paired profiles on merged main

**Recorded:** 2026-12-02 (Asia/Taipei)
**Main source:** 3ec549bd89c18a9a0ef9bdd0e217934833ff9f34
**Source tree:** 01d291cfb9cb431a5634c0e8eebea417ee518f05
**Scope:** RTX 3060, Windows 11, deterministic high-difficulty localhost Stratum fixture. No public pool or share was contacted.

## Method and controls

Two 12-second pairs used the same source tree, miner/helper/oracle binaries, profiler, fixture, host, device and driver. Each run used one worker, 512 nonces per search, and CUDA batch size 128. Pair 1 ran one-shot then persistent; pair 2 reversed the order. No separate GPU warm-up or driver reset was performed. “One-shot” here means a new helper process per request; “persistent” reuses one child across requests. These measurements do not represent a cold GPU or cold driver.

The profiler used its localhost-only high-difficulty fixture. All four profiles ended through the expected cooperative stop-file path with exit code 130; each recorded zero accepted, rejected, invalid, stale candidates, and pool errors. No candidate was returned, so helper-side and parent-side CPU digest verification time is unknown in these profiles. Fixed KAT and complete 32-byte digest parity were independently covered by the focused RTX 3060 correctness tests; these rate samples do not replace those checks.

The active-search rate is completed hashes divided by the miner's fully measured active-search duration. Whole-session rate is completed hashes divided by the miner session timer from run start through process exit. The two rates use different denominators. The profiler wall interval is reported in the raw records and is not substituted for either rate.

## Paired results

| Pair | Mode | Hashes / miner elapsed | Active-search rate | Whole-session rate | Search metrics |
| --- | --- | ---: | ---: | ---: | ---: |
| 1 | One-shot | 27,136 / 12.3573 s | 5,014.86 H/s | 2,195.94 H/s | 54 |
| 1 | Persistent | 49,664 / 12.3272 s | 5,027.53 H/s | 4,028.81 H/s | 97 |
| 2 | Persistent | 49,664 / 12.3373 s | 5,028.34 H/s | 4,025.51 H/s | 97 |
| 2 | One-shot | 27,648 / 12.3616 s | 5,025.15 H/s | 2,236.60 H/s | 54 |

These are short samples for this fixture and workload. The observed whole-session rates are not a performance target or a general speedup claim. One-shot active-search samples contain an occasional zero-duration boundary sample; medians and p95 below retain the profiler's sample counts.

## Lifecycle and CUDA measurements

Values are median / nearest-rank p95 in microseconds. Single persistent-child startup and teardown observations are shown as one value (n=1); they are not distributions.

| Component | Pair 1 one-shot | Pair 1 persistent | Pair 2 persistent | Pair 2 one-shot |
| --- | ---: | ---: | ---: | ---: |
| Helper startup | 3,704.5 / 4,373 (n=54) | 80,893 (n=1) | 75,696 (n=1) | 3,659.5 / 4,137 (n=54) |
| Device discovery | 16,478.5 / 17,493 (n=54) | 17,477 (n=1) | 17,136 (n=1) | 16,258 / 17,109 (n=54) |
| Context selection / initialization call | 42,659 / 52,011 (n=54) | 47,793 (n=1) | 43,574 (n=1) | 42,456.5 / 52,165 (n=54) |
| Bounded device-buffer allocation | 93.5 / 124 (n=54) | 117 (n=1) | 84 (n=1) | 78.5 / 123 (n=54) |
| CUDA timing-event creation | 12 / 16 (n=54) | 13 (n=1) | 11 (n=1) | 11 / 15 (n=54) |
| Device-buffer free | 180.5 / 270 (n=54) | 202 (n=1) | 252 (n=1) | 171 / 284 (n=54) |
| CUDA timing-event destruction | 2 / 6 (n=54) | 2 (n=1) | 4 (n=1) | 2 / 6 (n=54) |
| Matrix preparation CUDA event | 1,667.5 / 1,840 (n=54) | 1 miss at 1,746; 96 hits | 1 miss at 1,650; 96 hits | 1,664 / 1,799 (n=54) |
| GPU-kernel CUDA event | 102,026 / 103,770 (n=54) | 101,853 / 103,069 (n=97) | 101,859 / 103,023 (n=97) | 101,975 / 103,224 (n=54) |
| Host-to-device copy wall | 216 / 262 (n=54) | 37 / 82 (n=97) | 37 / 81 (n=97) | 216 / 268 (n=54) |
| Device-to-host copy wall | 102,073 / 103,811 (n=54) | 102,694 / 103,885 (n=97) | 102,633 / 103,893 (n=97) | 102,027 / 103,223 (n=54) |

Persistent matrix preparation includes zero-work cache hits in its distribution. Each profile had 96 matrix-cache hits and one miss. The miss is reported separately above; the median and p95 of the full 97-request matrix-preparation distribution are zero.

## Parent IPC, verification and cancellation boundaries

| Persistent parent boundary | Pair 1 median / p95 (n=97) | Pair 2 median / p95 (n=97) |
| --- | ---: | ---: |
| Request-frame send wall | 38 / 51 µs | 37 / 52 µs |
| Response decode wall | 9 / 12 µs | 9 / 13 µs |
| Terminal-frame receive wait | 103,031 / 104,259 µs | 102,960 / 104,364 µs |

Terminal-frame receive wait includes child scheduling and CUDA execution, so it is a response-wait boundary, not pure IPC latency. This profile returned no candidates; CPU verification for both layers is **not measured**, not zero.

The profile records stop-file-to-process-exit wall intervals of 97.230 ms and 96.728 ms for one-shot, and 64.552 ms and 80.437 ms for persistent. These intervals include the cooperative stop path, cleanup and process exit; they are not isolated cancellation-ack latency. Persistent teardown telemetry separately recorded device-buffer free of 202 / 252 µs and event destruction of 2 / 4 µs. No dedicated cancel-ack latency distribution was collected in these four profiles.

Device-wide one-second nvidia-smi samples reported a maximum of 812 MiB in every profile. This includes the baseline and any other GPU process and is not process-attributed VRAM. Per-run median temperature / power observations were 33 °C / 40.58 W (pair 1 one-shot), 35 °C / 41.76 W (pair 1 persistent), 36 °C / 42.02 W (pair 2 persistent), and 37 °C / 41.25 W (pair 2 one-shot). Graphics and memory clocks were observed by the profiler; no clock or power setting was changed. Process RSS was unavailable on Windows.

## Host, toolchain and provenance

- Host: Windows 11 build 10.0.26300; AMD64 Family 25 Model 97 Stepping 2, AuthenticAMD.
- GPU: NVIDIA GeForce RTX 3060, 12,288 MiB reported device memory, driver 610.88.
- Miner: MSYS2 UCRT64 GCC 16.2.0; the final incremental build check reported no work to do.
- CUDA helper: CUDA Toolkit 13.3.1 / nvcc 13.3.73, supported MSVC 19.44 host compiler, sm_86.
- Source commit: 3ec549bd89c18a9a0ef9bdd0e217934833ff9f34; its tree matches the reviewed PR source tree.
- Miner SHA-256: c9a32a4e81660d3d649580342adbead6410778dbdd170865bafcb5d837cb49e1.
- CUDA helper SHA-256: 30396504953f948b4c413330c08929b396384d6d1f9bb581496273e49437f190.
- Pinned-Core oracle SHA-256: 7b9af23bff28bbbc0677f7517b57e17a580c0f7a8c36384165d19a200e66a798.
- Profiler SHA-256: 1bdcff460a1d40ca5587024ba1b06b323d2ead04f1742d23b925fdb33cca64ee.
- Fixture SHA-256: 9efd5114ad711e83e62b2d30f4662de511f7afa055125f8fd5b934277d3762c5.

Run starts (UTC): pair 1 one-shot 02:47:27, pair 1 persistent 02:47:40, pair 2 persistent 02:47:52, pair 2 one-shot 02:48:05. The profiler records the full environment and timing distributions in each raw file:

- [Pair 1 one-shot](persistent-cuda-main-paired-2026-12-02/pair1-one-shot.json)
- [Pair 1 persistent](persistent-cuda-main-paired-2026-12-02/pair1-persistent.json)
- [Pair 2 persistent](persistent-cuda-main-paired-2026-12-02/pair2-persistent.json)
- [Pair 2 one-shot](persistent-cuda-main-paired-2026-12-02/pair2-one-shot.json)

This evidence does not change formal G0–G5 gates, Distribution License Compliance, or ADR-0001 Proposed status. No public pool, binary distribution, 24-hour soak, or GPU clock/power adjustment was performed.
