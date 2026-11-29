# PEPEPOW pool hashrate normalization — open investigation

**Status: unresolved; no pool, miner, consensus, share-target, or payout-accounting change was made.**

## Question

The pool activity estimator uses effective share difficulty × 2^32, while the current pool source defines its PEPEPOW diff-1 target as `0000ffff...` and says the Bitcoin diff-1 target is 65,536 times stricter. This suggests a possible 65,536× normalization discrepancy if effective difficulty is interpreted directly against that PEPEPOW target. Confirm the deployed semantics before changing any estimate.

## Current source evidence

The current `pool-pepepow` main was `7c5307f362c99156ad2732ad7224426a7c7eb25e` when checked on 2026-11-29.

- [`activity_engine.py` at that revision](https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/apps/pool-core/activity_engine.py#L20-L24) documents the formula as wire difficulty × 2^32 and defines `HASHES_PER_SHARE = 2^32`. Its `ActivityEngine.ingest_event` accumulates `event.difficulty` as accepted work ([lines 186–196](https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/apps/pool-core/activity_engine.py#L186-L196)); `_hashrate_for_window` multiplies that work by 2^32 ([lines 506–512](https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/apps/pool-core/activity_engine.py#L506-L512)).
- The public estimator helper documents and computes **effective difficulty × 2^32** ([lines 538–562](https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/apps/pool-core/activity_engine.py#L538-L562)). Current unit tests encode that interpretation, including a `0.0015` effective difficulty sample and an explicit test that does not use the wire difficulty ([test lines 4166–4215](https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/tests/test_stratum_ingress.py#L4166-L4215)). These are source/test findings, not a test run performed in this miner checkout.
- [`stratum_ingress.py` at that revision](https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/apps/pool-core/stratum_ingress.py#L70-L96) defines the PEPEPOW diff-1 target and 65,536 wire scale. `_share_accounting_difficulty` takes the assigned job difficulty or connection-state difficulty. Its difficulty notification code converts effective difficulty to miner wire difficulty at lines 3603–3618. This supports the view that the event path is intended to carry effective difficulty, but target arithmetic and deployed semantics still need end-to-end confirmation.
- The pool's own tests include estimator examples based on effective difficulty × 2^32 and a test that rejects wire difficulty as the estimator input. The source therefore has an internally explicit current contract even though the target baseline raises a separate normalization question.

## Deployment evidence

At `2026-11-29T14:35:35Z`, the read-only [`/api/health`](https://pool.pepepow.net/api/health) request returned status `ok`, version `0.3.0-runtime-activity`, and a fresh snapshot, but `buildSha` and `commit` were null. The [pool API documentation](https://pool.pepepow.net/api.html#L41-L45) describes this endpoint as reporting API health and snapshot freshness. The live deployment therefore could not be mapped to the inspected source commit. The health response is not evidence of which formula is deployed.

For the inspected pool source HEAD, the connected GitHub checks returned no PR-triggered workflow runs and no combined commit statuses. This does not establish that tests passed or that no other test mechanism exists. No pool tests were executed in this miner checkout.

## Required before a correction

1. Identify the exact source/image revision deployed behind the current pool API.
2. Trace the assigned effective difficulty from Stratum job creation through share validation, persisted `ShareEvent.difficulty`, activity ingestion, and the public API result.
3. Compare the mathematical expected-work factor against the actual PEPEPOW target at representative difficulties, including the 65,536 wire scale, without changing consensus validation or payout accounting.
4. Run the relevant estimator, Stratum, replay, and deployment-level tests at the exact deployed revision; compare pool estimates with matched accepted-share difficulty records and local hash totals.
5. Only then propose a narrowly scoped hashrate-display correction, separately from consensus, share target, and payout accounting.

Until these steps are satisfied, preserve the current implementation and label the estimator as an unresolved pool-side normalization question.
