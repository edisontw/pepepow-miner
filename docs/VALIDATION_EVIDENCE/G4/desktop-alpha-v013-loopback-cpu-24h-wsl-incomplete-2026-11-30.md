# WSL 24-hour localhost CPU loopback soak — incomplete

**Result: INCOMPLETE.** The scheduled one-shot checker did not produce a profile JSON. The run is not a 24-hour stability pass and does not change G1–G5 or release-gate status.

## Run and verification

- WSL distribution: Ubuntu.
- Source revision: `5ec451290fb8f48c896108a39a879acc47201d74`.
- Start recorded in the preserved provenance: `2026-11-30 04:18:37.44 +08:00`.
- Intended profile duration: 86,400 seconds; approximate window end `2026-12-01 04:18:38 +08:00`.
- The command used one CPU thread, a 4,096-nonce work range, and the `127.0.0.1` Stratum endpoint.
- Task Scheduler task `PepepowV013Loopback24hCheck-20261201` was scheduled for `2026-12-01 05:00 +08:00`; its observed `LastTaskResult` was `1`.
- The existing checker was run manually once at `2026-12-01 08:22:26 +08:00`. It reported `RUN_ENDED_WITHOUT_PROFILE_OUTPUT`, with no parse error.
- The expected profile `D:\Dev\pepepow-miner-v013-reliability\build\wsl-v013-loopback-cpu-24h-20261130.json` was absent. At verification, the runner was inactive, the miner process was absent, and no soak socket remained. CPU isolation was released; the soak was not restarted.

No actual elapsed duration, event counters, hashrate, RSS series, stop-file latency, or cooperative-exit result can be derived without the profile output. These values are unknown.

## Preserved local provenance

The original provenance and completion-check JSON remain in the local reliability worktree at `D:\Dev\pepepow-miner-v013-reliability\build\wsl-v013-loopback-cpu-24h-20261130-provenance.json` and `D:\Dev\pepepow-miner-v013-reliability\build\wsl-v013-loopback-cpu-24h-20261130-completion-check.json`; neither artifact was rewritten for this report.

| Artifact | SHA-256 |
| --- | --- |
| Provenance JSON | `331ade6fe9808112e306d9dadb15093bea6f96db25f668e90fabab2f78e8f259` |
| Completion-check JSON | `79278e4db81b6696aaa0a5f630e379b5ea0db3b9ee9943d92f833e0119fa6ddb` |
| Checker script | `1eac44ec3efe08513515bd37bb528faf6e74b7f18f8a632d74ba9ed1f125d906` |
| Tested miner binary | `a87c49139d28c76e3d519a115be5add0ba16be014e29692d2ad1e7412015b017` |
| Profiler script | `405e3a0d90474324e05d07e753dbd0ed0d72275f8e9b0efe2bc87f2c0e9a19c7` |

The checker confirmed the source revision matched the recorded expected revision. Since no profile was produced, no benchmark or stability metrics are reported.
