# Desktop Alpha persistent CUDA 10-minute stability run

**Recorded:** 2026-12-02 (Asia/Taipei)
**Source head at run start:** `00b863314503d6238aeeb652bb0460eab0172795`
**Scope:** Windows 11 localhost-only deterministic high-difficulty Stratum session on an RTX 3060. No public pool was contacted.

## Run result

The detached runner completed its requested 600 seconds and wrote a final summary, incremental event JSONL, heartbeat JSONL, and checkpoint. The miner followed the cooperative stop-file path and exited with code 130. The miner's measured lifetime was 600.704 seconds; the profiler window was 600.428 seconds. Stop-file request to miner exit was 84.040 ms. The persistent helper reported device-buffer cleanup of 197 µs and CUDA-event cleanup of 2 µs.

| Observation | Result |
| --- | ---: |
| Hashes | 2,361,728 |
| Search-metric events | 4,613 |
| Accepted / rejected / invalid / stale candidates | 0 / 0 / 0 / 0 |
| Pool errors | 0 |
| Matrix cache | 4,612 hits / 1 miss |
| Active-search rate (diagnostic) | 4,785.57 H/s |
| Whole-session rate (diagnostic) | 3,932.35 H/s |
| Heartbeat records | 22 (20 running, one stop request, one completed) |
| Process resource samples | 61 at 10-second intervals |
| Process-tree resource samples | 62 |

The miner's RSS ranged from 9.53 to 9.81 MiB (9.53 MiB first, 9.79 MiB last); private bytes ranged from 2.30 to 2.51 MiB (2.30 MiB first, 2.47 MiB last). Handle count was 143 first, 142 last, and 143 maximum; thread count was 11 first, 9 last, and 11 maximum. The helper's maximum observed RSS was 113.0 MiB and private bytes 201.2 MiB. These sampled OS counters remained bounded in this session; they do not establish behavior over 24 hours.

Post-exit observation retained both descendants and confirmed both dead: the CUDA helper and its `conhost.exe`. The miner root was also dead, `cleanup_confirmed` was true, and no tracked miner/helper process remained. WDDM did not expose process-attributed VRAM. Device-wide `nvidia-smi` sampling was kept separate; its 7,189 MiB maximum includes baseline and other GPU processes and is not an allocation measurement for this miner.

No candidate was returned in this high-difficulty session, so neither CPU digest recheck ran during this run. The required helper-side and parent-side complete 32-byte digest checks remain covered by the separately recorded KAT, CUDA parity, and loopback evidence. The rates above are descriptive stability-run telemetry, not a paired benchmark or a general performance claim.

## Host and provenance

- GPU: NVIDIA GeForce RTX 3060, 12,288 MiB reported device memory; driver 610.88.
- Host: Windows 11 build 10.0.26300; CUDA Toolkit overlay 13.3.1 / nvcc 13.3.73; MSVC 19.44 host compiler; native miner built with MSYS2 UCRT64 GCC 16.2.0.
- Run configuration: persistent mode, one worker, 512 nonces per search, CUDA batch size 128, 600-second duration.
- Miner SHA-256: `c743361d443302497b6a21095021381978fe754db10d4d5b7e34896252756509`.
- CUDA helper SHA-256: `5ee323dc78ba02496f4a476f94a06b8edbc36b34ca6386249b3a5b869a7cc681`.
- Pinned-Core CPU oracle SHA-256: `27c52e2877d0d3db2ef6127924e8d1d59b87716c8eeba38a2e9339883b35cb52`.
- Profiler SHA-256: `4d275db800eef9a0b79d3def72f81e353e6e29d267aafdc57ed5ecfaee865b40`.
- Fixture SHA-256: `9efd5114ad711e83e62b2d30f4662de511f7afa055125f8fd5b934277d3762c5`.
- Detached run ID: `persistent-cuda-stability-20261202T120855Z-d10ce065`, started `2026-12-02T12:08:55Z`.
- Raw artifacts remain outside the repository under `D:\AIData\benchmarks\pepepow-v014-desktop-alpha-20261202\final-persistent-cuda-stability\persistent-cuda-stability-20261202T120855Z-d10ce065`.

This 10-minute localhost stability result does not pass G2 or G4, replace the historical **INCOMPLETE** 24-hour soak, or change formal G0–G5, Distribution License Compliance, or ADR-0001 `Proposed` status. No public binary or release was produced, no production pool was contacted, and no GPU clock or power setting was changed.
