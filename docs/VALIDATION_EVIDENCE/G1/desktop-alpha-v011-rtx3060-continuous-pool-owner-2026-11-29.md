# Desktop Alpha v0.1.1 continuous RTX 3060 POOL — Owner evidence

## Provenance

- The Owner reports manually testing the private Windows Desktop Alpha v0.1.1 bundle on an NVIDIA RTX 3060 against the PEPEPOW LAB POOL endpoint `pool.pepepow.net:39333` using the real GUI-to-CLI backend.
- This is a new, separate continuous-mining run. It is not part of, and must not be added to, the earlier 37 accepted responses across four bounded POOL/SOLO configurations.
- The Owner reports that the miner continued beyond ten accepted shares and was stopped through the cooperative stop file.
- The GUI event stream was truncated. The values below are Owner-provided aggregate results, not a reconstructed raw Miner JSONL stream.
- No payout address is included.

## Reported results

| Field | Result |
| --- | ---: |
| Elapsed time | 792.952061 seconds |
| Accepted shares | 258 |
| Rejected shares | 6 |
| Rejected share rate | 2.27% (6 / (258 + 6)) |
| Stale candidates | 46 |
| Invalid | 0 |
| Pool errors | 0 |
| Hashes | 55,552 |
| Average search rate | 863.809201 H/s |
| Whole-session hash rate | 70.057199 H/s (55,552 / 792.952061) |
| Accepted work rate | 31.984824 H/s |
| Stop reason | `stop_file` |

The report demonstrates that v0.1.1 continuous mode did not stop at the previous ten-share limit and that the Owner ended the session with a cooperative stop request. The three rates describe different quantities: search rate is averaged over active hashing time; whole-session rate divides the reported hashes by wall-clock elapsed time; accepted work rate is difficulty-weighted pool work and is not a local hash measurement.

## Evidence limits and gate status

- The truncated event stream prevents independent reconstruction of individual submissions or rejected responses. No per-share nonce, full digest, job ID, exact job-transition timeline, or absolute start/end timestamp is available.
- The six rejected responses cannot be attributed to a job transition from the supplied data. Do not classify them as stale. The separate 46 stale-candidate count does not establish that any rejected share was stale.
- This run does not include a supplied CUDA CPU-recheck count, GPU telemetry/resource samples, or an untruncated event file. Do not invent these values.
- The Owner reports physical RTX 3060 and real-pool operation; this run was not independently reproduced in this development session.
- **G1, G2, and G4 remain unaccepted.** This continuous run is supplementary Owner evidence and does not replace any formal sample-size, platform, stability, or other gate requirements. Distribution License Compliance remains an independent pre-release gate.
