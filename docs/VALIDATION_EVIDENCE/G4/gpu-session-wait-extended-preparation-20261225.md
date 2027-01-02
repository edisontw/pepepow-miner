# Extended session wait validation preparation

The extended runner prepares two reversed, ten-second localhost profile pairs
at CUDA batch sizes 64, 128 and 256. It also schedules six job replacements
per variant and batch size. The strict engine and pinned oracle are shared.
The Windows supervisor requires explicit Owner approval, a 30-second idle
average at most 20%, and a stop on sustained utilization above 35% or another
GPU compute client. The total budget is 300 seconds, including preflight.
Only processes owned by the supervisor are contained and stopped.

The job-update probe timestamps externally observed cancellation, stale-work
classification and replacement start. It requests a cooperative stop and
records time to process exit. The measurements include event delivery and
reader scheduling. They do not measure pool network latency.

## CPU-only checks

The native Windows loopback probe passed 12 job replacements for each binary.
The baseline cancellation observation median was 0.764 ms and p95 was
0.964 ms. The notification candidate measured 9.044 ms and 10.233 ms.
Stop-to-exit was 43.1 ms and 43.8 ms respectively. These results show a
possible responsiveness cost that must be considered alongside throughput.
An additional six-update candidate run passed after the probe was finalized.

The extended runner's schedule, artifact checks and aggregation are covered
by GPU-free unit tests. No extended GPU result is implied by these checks.
The previous short GPU comparison remains in the
[earlier report](gpu-session-wait-gpu-20261225.md). The candidate remains
loopback-only and default-off. Stage 7 remains NO-GO.

## Reproduction

Build the two miner targets as described in the
[CPU follow-up](gpu-session-wait-20261225.md). Run
`python -B -m unittest discover -s tests -p test_gpu_session_wait_long.py`
for the offline runner contracts. The extended GPU runner is
`tools/research/gpu_session_wait_long.py`. Its `--analyze` option reads saved
profiles without launching GPU work. A new GPU run requires the Owner's
approval and explicit paths to both miners, the strict helper and the oracle.
