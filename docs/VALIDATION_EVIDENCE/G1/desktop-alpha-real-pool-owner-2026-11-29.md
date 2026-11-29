# Desktop Alpha real POOL acceptance — Owner report (2026-11-29)

## Provenance and evidence limits

- The Owner manually operated the relocated Windows Desktop Alpha bundle built from main `5991c5b93ace6e7d91e28a2757b2d6e3708ce124` (PR #54).
- The GUI used its real Miner CLI backend in POOL mode against `pool.pepepow.net:39333`; these results are distinct from mock-backend tests.
- The Owner reported successful connection, authorization, work search, share submission, and accepted responses for both CPU and CUDA modes.
- The Owner did not supply original miner-emitted JSONL with this report, and none was found among the inspected relocated bundle files. The adjacent JSONL file is a sanitized transcription of the aggregate figures supplied by the Owner, not raw event output. It contains no payout address or login.
- Exact start/end timestamps, per-share nonces and full digests, and resource samples were not supplied with this report. Do not infer these fields or treat the aggregate transcription as a complete raw evidence stream.
- The reported H/s values are approximate local rates calculated from `search_metrics` cumulative search time. They are short-run observations, not pool-side effective hashrate or a benchmark.

## Owner-reported results

| Mode | Submitted / accepted / rejected | Hashes | Candidates | Stale candidates | CPU recheck | Invalid | Pool errors | Stop reason | Approx. local hashrate |
| --- | ---: | ---: | ---: | --- | ---: | ---: | ---: | --- | ---: |
| CPU | 7 / 7 / 0 | 1,536 | 9 | 1 | not applicable | 0 | 0 | `stop_file` | 7,137 H/s |
| CUDA | 10 / 10 / 0 | 1,920 | 11 | 1 | 11/11 passed | 0 | 0 | `response_goal` | 821 H/s |

This is the first Owner Desktop Alpha CPU/CUDA real-POOL acceptance reported for the project and the first reported CUDA real-pool accepted shares. It demonstrates a successful bounded live path for this Windows bundle and endpoint. It does not establish rejection-rate confidence, block discovery, payment, cross-platform parity, or long-duration stability.

## Gate status

- **G1 remains NOT PASSED.** The existing acceptance plan requires at least 1,000 answered shares for each major platform/mode configuration and also requires the outstanding Linux, SOLO, reconnect/failover, and other protocol conditions. These 7 CPU and 10 CUDA accepted shares are initial interoperability evidence only. Preserve the separate historical Windows CPU CLI run of 1,000 replies (992 accepted, 8 generic rejected); do not combine the samples or repeat it.
- **G2 remains NOT ACCEPTED.** This Owner-operated live flow adds Windows GUI-to-real-CLI evidence, but does not complete clean-install, full user-flow, sleep/resume, long-duration, or Linux GUI/tray acceptance.
- **G4 remains NOT ACCEPTED.** CUDA produced 10 accepted real-pool shares with all 11 candidates passing CPU recheck, but per-configuration sample requirements, Linux CUDA, SOLO, and long-duration driver/resource observation remain open.
- Distribution License Compliance remains a separate pre-release gate. This is local Owner testing evidence; it does not authorize public binary distribution.
