# GPU session wait comparison

## Result

The Owner approved one local offline comparison with a 150-second total limit,
a 30-second idle average at most 20%, and a stop on sustained utilization above
35% or other GPU compute work. The two supervised attempts used 75.64 seconds
in total. Idle averages were 9.65% and 9.98%. Observed temperatures were
32–36 °C. No unrelated service was stopped and no system setting was changed.

The second attempt completed all four profiles. Its final aggregation failed
on a candidate-name lookup, which was corrected using the saved profiles.
The first attempt stopped after the baseline on a configuration-key error.
Both stop receipts remain preserved. The recovered analysis verifies the
binary, profiler, fixture and configuration identities.

| Measurement | Baseline pair 0 / 1 | Notification pair 0 / 1 |
| --- | ---: | ---: |
| Active search H/s | 4,893 / 4,921 | 4,922 / 4,920 |
| Whole-session H/s | 3,836 / 3,883 | 4,399 / 4,371 |
| Backend minus worker per search | 15.03 / 14.98 ms | 0.32 / 0.32 ms |
| Stop file to process exit | 91.8 / 108.7 ms | 60.9 / 61.1 ms |

Median paired changes were +0.29% active and +13.63% whole-session throughput.
The two whole-session gains were +14.68% and +12.57%. The profiles used the
same strict CUDA search helper and pinned CPU oracle, one worker, 512 nonces
per search and a CUDA batch size of 128. The helper matches the previously
validated Stage 8 artifact. No new kernel or digest arithmetic was introduced.

The two-second windows stopped by time, so completed nonce counts differed.
The stop-to-exit interval includes process teardown and does not establish
network response latency. These short localhost measurements support further
research. They do not establish a production pool rate or justify a default
change. Stage 7 remains NO-GO.

## Evidence and next work

The [machine-readable record](gpu-session-wait-gpu-20261225.json) contains
artifact and receipt hashes, profile values and limitations. Raw profiles and
stop receipts remain in the development host's `build/stage8-20261225` tree.
The [CPU follow-up](gpu-session-wait-20261225.md) records the synthetic probe
and native loopback tests.

Use `tools/research/gpu_session_wait_compare.py --analyze <run-directory>
--output <new-file>` to recover the saved completed profiles without launching
GPU work. A future GPU comparison requires fresh Owner approval. Before
considering a default change, measure longer runs, cancellation and job-update
latency under traffic, and repeat the comparison across batch sizes. The
research miner remains restricted to loopback endpoints.
