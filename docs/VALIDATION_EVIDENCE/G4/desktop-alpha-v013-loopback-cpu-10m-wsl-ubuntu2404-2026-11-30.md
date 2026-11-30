# Desktop Alpha v0.1.3 WSL CPU loopback soak

- **Run date:** 2026-11-30 (Asia/Taipei)
- **Source head:** `d54f592f2e5e71cba41a0a956fa3cb215b90e690`
- **Scope:** One CPU worker, deterministic high-difficulty Stratum fixture bound to `127.0.0.1`; no public-pool or external mining connection.

## Environment and provenance

- Ubuntu 24.04.4 LTS under WSL2, x86_64, Linux kernel `6.18.58.1-microsoft-standard-WSL2`.
- The miner binary SHA-256 was `A87C49139D28C76E3D519A115BE5ADD0BA16BE014E29692D2AD1E7412015B017`.
- The profiling script snapshot used during this run had SHA-256 `4A5AFDCDB09632B88F23774EEA4D079CAA217CFC5CA6FE1CE5ECEA585D32E60B`. A later follow-up bounds the stderr tail and records the profiler SHA in new profiles; the binary and measurement behavior are unchanged.
- The machine-readable profile is [desktop-alpha-v013-loopback-cpu-10m-wsl-ubuntu2404-2026-11-30.json](desktop-alpha-v013-loopback-cpu-10m-wsl-ubuntu2404-2026-11-30.json), SHA-256 `A7AA5D8BD2299B3F8AFC38FB9ECD9A30ABC24EB4A9A26B3C1ECEE60EF1AAEE33`.

## Run result

The miner ran for `600.27` seconds, completed `22,230,948` hashes and emitted `5,428` search-metrics samples. It exited with the expected cooperative stop code `130` (`stop_file`); stop-file-to-exit time was `31.97` ms. The harness observed zero accepted shares, rejected shares, stale candidates, invalid candidates, and pool errors. With no accepted shares, accepted-work rate is not applicable.

| Metric | Result |
| --- | ---: |
| Average active search rate | 37,281.7 H/s |
| Whole-session rate | 37,034.9 H/s |
| Whole-session / active rate | 99.34% |
| Median active search interval | 109.615 ms |
| P95 active search interval | 112.536 ms |
| Median backend search-call wall time | 110.172 ms |
| P95 backend search-call wall time | 113.318 ms |
| Median job preparation | 7 μs |
| Median unclassified search-window time | 65 μs |
| P95 unclassified search-window time | 91 μs |
| Cumulative wait for initial Stratum work | 42.298 ms |

The worker socket-poll interval duration overlaps worker execution; these values are not exclusive buckets and must not be added together. `socket_poll_interval_samples` is a count, not a duration.

## Memory observation and limits

The miner RSS sampler collected 61 `/proc/<pid>/status` readings at 10-second intervals. RSS was `8,392,704` bytes at the first sample and `8,417,280` bytes at the last sample, a `24 KiB` difference; the recorded median and maximum were both `8,417,280` bytes. This is a short process observation, not proof of a stable 24-hour memory plateau.

The profile collector uses a 10,000-row deterministic timing reservoir, exact counts with an overflow event bucket, and a one-day maximum run duration. The 5,428 metric rows in this run all fit in the reservoir. This local result does not explain the much larger active-to-whole-session gap in the historical public-pool sample: its GUI stream was truncated and six rejection reasons remain unknown.

This is WSL2 CPU loopback evidence only. It does not establish bare-metal Linux, Linux CUDA, public-pool behavior, or 24-hour acceptance. G1–G5 and Distribution License Compliance remain open.
