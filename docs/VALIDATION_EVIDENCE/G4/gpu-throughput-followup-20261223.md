# Corrected-helper offline paired follow-up

## Outcome

The Owner approved at most 150 seconds for two reversed pairs in each mode,
with one worker and six-second localhost profiles. The supervisor stopped
after a new GPU client appeared outside the owned job. The watchdog recorded
55.29 seconds elapsed, and the supervisor recorded 48.96 seconds before
stopping. No restart was attempted.

Five of eight profiles completed. One pair per mode is available, and one
strict persistent profile is unmatched. The proposed baseline had 25 clients.
One had disappeared by preflight, leaving 24. The stopping client was absent
from the proposal and outside the owned job. The five preflight utilization
samples were 0%. The new client's origin was not established.

## Paired observations

| Mode | Strict active H/s | Candidate active H/s | Active gain | Strict session H/s | Candidate session H/s | Session gain |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| One-shot | 4,977.17 | 5,167.92 | 3.83% | 2,024.48 | 2,059.79 | 1.74% |
| Persistent | 4,982.82 | 5,206.01 | 4.48% | 3,944.88 | 3,945.23 | 0.009% |

Each row is one pair. No candidates were returned in the paired profiles.
Both persistent runs recorded 48 cache hits and one miss. All completed
profiles confirmed process-tree cleanup. The short, interrupted comparison
cannot establish repeatable session gains. The unmatched profile is excluded
from the gains.

**Decision remains NO-GO for promotion.** The exact FP64 lookup candidate
remains opt-in. Strict remains the default. Hardware counters and live-pool
performance remain unmeasured.

## Controls and identities

The [approved manifest](gpu-throughput-followup-manifest-20261223.json)
records the corrected strict and candidate executables, miner, oracle,
source, dependencies, watchdog and authorization receipt. The
[watchdog receipt](gpu-throughput-followup-watchdog-20261223.json)
records the exit and elapsed time. The
[analysis](gpu-throughput-followup-analysis-20261223.json) records
post-run profile hashes and the supervisor receipt hash.

The supervisor used a 110-second worker budget and the outer watchdog
enforced a 140-second deadline with a five-second termination wait. The
fixed idle ceiling was 20%, derived from the approved 10% maximum
observation plus ten percentage points. New external clients stopped the
owned job. The supervisor samples client lists and idle utilization.
WDDM does not attribute total utilization to individual clients during
execution.

Raw profiles, logs, the authorization receipt and the verified source
snapshot remain under `build/gpu-throughput-20261223/followup-20261223`.
The source and artifact manifest was verified again after stopping. The
analysis hashes were captured after the run. No public pool was contacted
and no power or clock settings were changed.

## Offline analysis

The following PowerShell command reads the retained files and requires a new
output path. It starts no GPU work.

~~~powershell
$b = 'build/gpu-throughput-20261223/followup-20261223'
python -B tools/gpu_throughput_followup_report.py `
  --manifest "$b/manifest-approved.json" `
  --run "$b/paired-run" `
  --watchdog "$b/paired-run.watchdog.json" `
  --output "$b/paired-analysis-new.json"
~~~

Fourteen GPU-throughput Python tests and the Windows owned-job self-test
passed. Another GPU attempt requires a fresh background agreement and
bounded authorization after this stop.
