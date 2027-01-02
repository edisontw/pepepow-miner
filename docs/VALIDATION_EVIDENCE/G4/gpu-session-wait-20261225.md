# Session wait research follow-up

## Finding

The Stage 8 profiles show approximately 14.2–15.8 ms per search between
the host backend wall interval and the worker execution interval. The miner
checks a worker flag around a 1 ms socket poll. In a CPU-only Windows
loopback probe using the same socket helper, the median delay from worker
completion to observation was 15.6–16.0 ms with polling. The notification
candidate measured 0.005–0.008 ms in the synthetic probe.

This supports investigating the wait path. It does not establish that the
entire difference in the GPU profiles is polling latency. The worker and
backend intervals also include scheduling and other work. CUDA event times
and host wall times use different clocks. Socket polling overlaps the worker
and must not be added to the worker time.

Across the six saved Stage 8 profiles, the approximate session accounting is
shown below. The [machine-readable record](gpu-session-wait-20261225.json)
contains each run, source identities and profile hashes.

| Component | Range across runs |
| --- | ---: |
| GPU event time | 1.79–1.95 s |
| Worker wall minus GPU event time | 0.20–0.30 s |
| Backend wall minus worker wall | 0.27–0.29 s |
| Job preparation | 0.001–0.002 s |
| Session time outside backend and preparation | 0.029–0.036 s |

The final component includes other session work. Stop-file-to-exit is an
external interval and can overlap these components. The short profiles stopped
on elapsed time, so completed nonce counts differ between runs.

## Candidate and validation

`PEPEPOW_SESSION_WAIT_RESEARCH=ON` builds the separate
`pepepow-session-wait-research-miner` target. It permits only `127.0.0.1`
endpoints. The candidate checks socket readiness without blocking, then waits
up to 1 ms for worker completion. Normal miner targets retain the existing
wait path. The candidate does not change hashing or consensus arithmetic.

Native Windows CPU-only loopback profiles used two reversed pairs of two
seconds each, one worker and 512 nonces per search. The median paired change
was +0.64% for active search and +19.34% for whole-session throughput.
Baseline whole-session rates were 32,040 and 32,155 H/s. Candidate rates
were 38,289 and 38,318 H/s. These short CPU measurements cannot predict GPU
gains. Socket response latency under sustained network traffic remains open.

The native loopback suite passed with the research binary. Additional
mock-engine tests passed for job replacement and reconnect/failover without
launching CUDA. No GPU workload was run for this follow-up. Stage 4.1
hardware counters remain unavailable and Stage 7 remains NO-GO.

## Reproduction

Build the existing pinned native miner with
`PEPEPOW_NATIVE_STRATUM_SEARCH=ON`, `PEPEPOW_ENABLE_LIVE_POOL_MINER=ON` and
`PEPEPOW_SESSION_WAIT_RESEARCH=ON`. Compare `pepepow-live-miner` with the
research target using `tools/profile_loopback_mining.py --device cpu` and
separate output paths. Reverse the order for the second pair. CPU profiles
do not query or sample the GPU.

The standalone CPU probe can be built and tested with
`cmake -S tools/research/session_wait -B build/session-wait-probe` and
`cmake --build build/session-wait-probe`. Run `ctest` in that build directory
and run `pepepow-session-wait-probe` for the synthetic timing output.
Analyze the six original Stage 8 profiles with
`python -B tools/research/gpu_session_timing_analyze.py --profiles <directory> --output <new-file>`.
The analyzer requires complete sample coverage and matching profile identities.

Next, request a fresh bounded Owner-approved GPU comparison using the same
strict engine, identical conditions and reversed pairs. Check full-digest
parity, whole-session rate, cancellation latency and temperature before any
promotion. No public pool or release is authorized.
