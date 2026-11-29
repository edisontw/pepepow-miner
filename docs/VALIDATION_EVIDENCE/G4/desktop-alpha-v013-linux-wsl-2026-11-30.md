# Desktop Alpha v0.1.3 Linux WSL build and loopback evidence

- **Run date:** 2026-11-30 (Asia/Taipei)
- **Source head:** `4f768af081e03da03ce031b1865faa771fd763f4`
- **Scope:** WSL2 Release build, offscreen GUI/CLI regression tests, and a bounded localhost-only CPU profile. No public pool was contacted.

## Environment

- Ubuntu 24.04.4 LTS under WSL2, x86_64, Linux kernel `6.18.58.1-microsoft-standard-WSL2`.
- GCC/G++ 13.3.0, CMake 3.28.3, Ninja 1.11.1, Python 3.12.3.
- Qt 6.4.2 and OpenSSL 3.0.13.
- PePe-core `bc08108ceccd957c79040dc7fedc1d56d8d47f97` and OpenLibm v0.8.7 `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`.
- WSL `nvidia-smi -L` listed an RTX 3060, but `nvcc` was unavailable. This record does not establish Linux CUDA compilation or device support.

## Build and regression results

- OpenLibm built from the pinned upstream commit in an isolated ignored build directory. The pre-existing dependency checkout was left untouched.
- CMake Release configuration built the CPU HooHash reference, offline miner, opt-in CPU/CUDA-process CLI targets, and Qt Desktop Alpha.
- Build: 50/50 targets succeeded.
- CTest: 35/35 passed in 8.20 seconds. Coverage included CPU accounting, native search, decoder and child-process contracts, Stratum endpoint and nonce cursor, offline/live-product loopback, GUI mock and tray behavior, settings, telemetry parsing, English/Traditional Chinese layout at 100–200% scale, GUI-to-CLI lifecycle, reconnect, and search-failure status.
- Qt GUI tests used `QT_QPA_PLATFORM=offscreen`; this verifies application behavior in the Qt test platform, not a visible Linux desktop session or tray host.

## 120-second CPU localhost profile

The deterministic high-difficulty Stratum fixture listened only on `127.0.0.1`. The CPU miner used one thread and a 512-nonce batch. The profile recorded 7,905 search samples and 4,047,360 hashes over 120.06 seconds. It reported zero accepted shares, rejected shares, stale candidates, invalid candidates, and pool errors. Stop reason was `stop_file`; the miner returned the expected cooperative-stop exit code 130, and stop-file-to-exit time was 16.2 ms.

| Metric | Result |
| --- | ---: |
| Average active search rate | 35,458.8 H/s |
| Whole-session rate | 33,710.6 H/s |
| Whole-session / active rate | 95.1% |
| Median active search interval | 14.375 ms |
| Median backend search call wall time | 15.328 ms |
| Median job preparation | 6 μs |
| Median unclassified search-window time | 60 μs |
| P95 unclassified search-window time | 83 μs |

These measurements show a 4.9% active-to-session gap for this controlled WSL CPU loopback run. Timing categories overlap and should not be added as exclusive durations. One mid-run process sample showed about 8 MiB RSS; it is not a memory-growth or long-duration acceptance result. This run does not explain the much larger gap in the historical continuous public-pool sample, whose reject reasons and per-submit evidence remain unknown.

The machine-readable record is [desktop-alpha-v013-loopback-cpu-wsl-ubuntu2404-2026-11-30.json](desktop-alpha-v013-loopback-cpu-wsl-ubuntu2404-2026-11-30.json), SHA-256 `0a4b3eb09ff26bd1148c302cfba2fb61656ab334222a5375af1f8f33abddc776`.

## Reproduction

Configure CMake with `PEPEPOW_NATIVE_STRATUM_SEARCH=ON`, `PEPEPOW_ENABLE_LIVE_POOL_MINER=ON`, `PEPEPOW_ENABLE_DESKTOP_ALPHA=ON`, the pinned Core checkout and SHA above, and the OpenLibm v0.8.7 include directory and static library. When the shared Windows Core checkout is mounted in WSL, pass Windows Git's line-ending behavior to the CMake-triggered Git cleanliness check for that command only:

```bash
env GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=true \
  cmake --build build/wsl-v013-release --parallel 8
ctest --test-dir build/wsl-v013-release --output-on-failure --parallel 4
```

The profile runner resolves a Windows linked-worktree `.git` pointer into its WSL `/mnt/<drive>/...` path automatically. The initial profile was 120 seconds; the current runner supports up to 86,400 seconds with bounded event counts, metric samples, and stderr retention. To reproduce the original 120-second profile:

```bash
python3 tools/profile_loopback_mining.py \
  --miner build/wsl-v013-release/pepepow-live-cpu-miner \
  --device cpu --seconds 120 --nonce-count 512 --threads 1 \
  --output build/wsl-v013-loopback.json
```

On a normal Linux clone, the CMake line-ending override is unnecessary.

## Acceptance boundary

This is not bare-metal Linux, physical Linux desktop, Linux CUDA, or public-pool acceptance. G1/G2/G3/G4/G5 remain unaccepted, and distribution-license compliance remains a separate pre-release gate. The 120-second run does not replace a longer stability observation.
