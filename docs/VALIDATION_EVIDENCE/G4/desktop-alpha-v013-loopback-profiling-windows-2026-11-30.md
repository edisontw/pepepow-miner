# Desktop Alpha v0.1.3 localhost profiling and Windows regression evidence

- **Run date:** 2026-11-30 (Asia/Taipei)
- **Source:** `35cd08b36883bbdd576c2bcd605b72085dbb5416`
- **Local branch:** `codex/desktop-alpha-v0.1.3-reliability`
- **Host:** Windows 11 Pro x64, build 26300
- **GPU:** NVIDIA GeForce RTX 3060, compute capability 8.6
- **CUDA compiler:** NVIDIA CUDA Toolkit 13.3.73

## Scope

The runs below bind only to `127.0.0.1` and use the repository's deterministic Stratum loopback fixture with difficulty `1e15`. The miner is stopped by its local stop file after ten seconds. Neither run contacts a public pool or produces a share. These are short diagnostic profiles with a 512-nonce search range and one CPU thread; they are not mining acceptance or G1 evidence.

The JSON records contain timing fields, aggregate counters, build hashes, and host/build metadata. They omit payout address, login, job payload, candidate data, and raw event streams.

## Results

| Profile | Search samples | Hashes | Active search rate | Whole-session rate | Median search wall | Median active time |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| CPU, one thread | 630 | 322,560 | 39,918 H/s | 32,221 H/s | 15.783 ms | 12.769 ms |
| CUDA, batch 128 | 43 | 21,888 | 5,011 H/s | 2,167 H/s | 237.158 ms | 102.091 ms |

Both runs ended with zero accepted, rejected, stale, invalid, or pool-error shares. CPU cooperative stop completed in about 3.9 ms; the CUDA stop completed in about 77.9 ms while a child search was active.

The CLI recorded process startup / connection setup at 0.719 / 4.485 ms for CPU and 1.200 / 20.199 ms for CUDA. The CUDA loopback's host process was already running when it opened the local listener; the connection timing includes the TCP setup to that listener.

### CUDA phase distribution

Across 43 search calls, median / p95 timings were:

- CUDA child startup: 3.480 / 3.863 ms.
- CUDA child wait: 217.304 / 218.772 ms.
- CUDA process wall: 221.854 / 223.637 ms.
- Job preparation, including matrix setup: 1.663 / 1.751 ms.
- GPU kernels: 102.091 / 103.274 ms.
- Host-to-device transfer: 0.229 / 0.257 ms.
- Device-to-host transfer: 102.012 / 103.197 ms.
- Miner-side result decode: 0.111 / 0.141 ms.
- Child cleanup: 0.084 / 0.106 ms.

By inclusive wall time, CUDA child wait/process execution dominates this small-batch profile. The next largest measured stage is the GPU kernel; matrix/job preparation is about 1.7 ms median, and host-to-device copy, result decode, and cleanup are each below 0.3 ms median. CUDA wait contains the kernel and related completion waits, so these numbers describe nested/overlapping phases rather than additive costs.

Device-to-host wall time overlaps queued GPU work and must not be added to kernel time. Worker execution and socket polling also overlap. The profile's median whole-session/active-rate ratio was 43.2% for this deliberately small batch. This points to per-search child execution/wait time as a measurable cost in this setup; it does not explain the separate historical 792.952-second run.

## Historical continuous-session comparison

The separately reported v0.1.1 RTX 3060 POOL session remains 258 accepted, 6 rejected, 46 stale candidates, 55,552 hashes over 792.952061 seconds, with 863.809 H/s active search and 70.057 H/s whole-session rate. Its reported whole/active rate ratio is about 8.1%. Its GUI event stream was truncated and the six rejection reasons remain unknown. No individual submit evidence or cause is inferred from that run.

The new localhost profile is not comparable as a before/after benchmark: it uses a 512-nonce batch, ten seconds, no accepted shares, and a different instrumentation build. The new timers now expose process startup, connection setup, job preparation, CUDA child startup/wait/cleanup, GPU kernel, transfers, CPU recheck, worker/socket overlap, and unclassified search time. An owner-authorized long run would be needed to attribute the old session's remaining time precisely; no new live mining was performed.

## Windows validation

- Windows Release native build completed with MSYS2 UCRT64 GCC 16.2.0 and Qt.
- `ctest --test-dir build/v013-windows-release --output-on-failure --parallel 4`: **35/35 passed** in 10.46 seconds. Coverage includes loopback job/difficulty/reconnect/submit-timeout cases, nonce cursor, CUDA process/decoder contracts, GUI-to-CLI lifecycle and child exit, English/Traditional Chinese, tray, NVIDIA telemetry parsing, and 100%–200% DPI layouts.
- CUDA Release engine built with CUDA 13.3.73 and MSVC 19.44 for RTX 3060 sm_86. The local device contract passed target equality, target ±1, batch coverage, matrix reuse, `UINT32_MAX`, cancel-file and deadline cancellation, and CPU full-digest candidate recheck. The separate deadline-during-successful-recheck case suppressed a candidate that completed after the deadline.
- The GUI event collector now bounds line sizes and per-turn reads, and its temporary JSONL spool is capped at 4 MiB with rotation. GUI smoke cases exercise oversized stdout/stderr lines, redaction, rotation, suppression, and bounded shutdown. The on-screen log retains at most 1,000 blocks.
- CUDA stage timing is optional. If timing fields are absent, the dashboard reports N/A rather than estimating active search time.

## Evidence files

- [CPU localhost profile JSON](desktop-alpha-v013-loopback-cpu-windows-2026-11-30.json)
- [CUDA localhost profile JSON](desktop-alpha-v013-loopback-cuda-windows-2026-11-30.json)
- [Historical v0.1.1 continuous POOL report](../G1/desktop-alpha-v011-rtx3060-continuous-pool-owner-2026-11-29.md)

## Limits and next work

These results do not change G1, G2, G4, or Distribution License Compliance status. Linux, 24-hour stability, sleep/resume, and public-pool behavior were not tested in this phase. The Windows Owner test bundle is built and tested separately; it is not a public release and must remain private while package-specific license review is pending.
