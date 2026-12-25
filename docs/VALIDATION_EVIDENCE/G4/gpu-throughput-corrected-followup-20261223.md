# Corrected-helper paired session follow-up

## Scope and result

Following the Owner's instruction to analyze and continue, the comparison
used a fresh five-sample background snapshot under the existing 150-second
cap. The snapshot contained 15 stable client IDs and utilization readings of
3%, 2%, 3%, 5% and 2%. The supervisor's preflight readings were all 2%.
No client changed during the supervised run.

Eight six-second localhost profiles completed in 89.09 seconds total.
Each of two reversed pairs tested strict and FP64 lookup helpers in one-shot
and persistent modes, with one worker, 512 nonces per search and a batch
size of 128. The watchdog completed within budget. All eight miner
process trees confirmed cleanup. The session contacted only the local
fixture and made no power or clock changes.

## Paired measurements

| Mode | Pair | Strict active H/s | LUT active H/s | Active gain | Strict session H/s | LUT session H/s | Session gain |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| One-shot | 0 | 4,984.24 | 5,186.85 | 4.07% | 2,103.70 | 2,079.75 | −1.14% |
| One-shot | 1 | 4,970.26 | 5,188.18 | 4.38% | 2,105.97 | 2,182.14 | 3.62% |
| Persistent | 0 | 4,979.94 | 5,200.68 | 4.43% | 3,948.83 | 3,947.64 | −0.03% |
| Persistent | 1 | 4,971.87 | 5,191.63 | 4.42% | 3,959.31 | 3,950.22 | −0.23% |

Across two pairs, the median active gains were 4.22% one-shot and 4.43%
persistent. The median whole-session gains were 1.24% one-shot and −0.13%
persistent. Every measured session delta stayed within the stage 3 2%
regression limit. The one-shot session result varied in sign. The persistent
result was slightly negative in both pairs.

No candidates were returned. These short localhost sessions provide no
accepted-work or pool evidence and do not establish a repeatable session
gain for promotion. The exact FP64 lookup remains an opt-in research
candidate, and the strict path remains the default.

## Verification and limits

The manifest was verified before and after the run. It records the
15-client baseline, corrected strict and candidate helpers, miner, oracle,
source and pinned dependencies. The
[analysis](gpu-throughput-corrected-followup-analysis-20261223.json)
contains all eight profile hashes and both paired calculations. The
[approved manifest](gpu-throughput-corrected-followup-manifest-20261223.json)
and [watchdog receipt](gpu-throughput-corrected-followup-watchdog-20261223.json)
record the run scope, identity and elapsed time. Raw profiles and logs remain
under `build/gpu-throughput-20261223/followup-current-20261223`.

This run did not collect hardware counters or repeat the digest-stage
full-million test. Stage 4 hardware profiling and broader performance
evidence remain open. No public pool was contacted.

## Decision

Retain NO-GO for promotion. The corrected helper stayed within the measured
session regression bound and increased the measured active rate. The two
short one-shot pairs disagreed on whole-session gain, and the persistent
whole-session gain was negative in both pairs.
