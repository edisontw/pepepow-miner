# PEPEPOW Miner — Stratum Scheduling and Share Quality

Research date: **2026-11-30 (Asia/Taipei)**

This document covers only Phase II Research 06, as specified in the attached brief. It does not redo Research 04 or 05, does not produce the Codex integration summary, and does not modify production code, acceptance gates, release policy, pool state, or GitHub. [source gap: the Owner-supplied research brief is not included in this repository]

Examined miner revisions are `main` at `3f0b6b1a3f141328694b0fad19ce9cfcb921130d` and PR #61 HEAD at `5ec451290fb8f48c896108a39a879acc47201d74`. PR #61 is the draft `codex/desktop-alpha-v0.1.3-reliability` branch and its public commit list ends at `5ec4512`; the development-status diff explicitly records the full `main` SHA and the v0.1.3 branch state.  ([source references](#miner-source-set))

For `pool-pepepow`, the current public `main` source, protocol documentation, Stratum ingress, protocol helpers, and tests were inspected, but the available public web surface did not expose a reliable immutable HEAD SHA. Therefore the pool source findings below are **VERIFIED SOURCE** as to the inspected current files, while the exact pool revision remains **UNKNOWN / REQUIRES LOCAL CONFIRMATION** before implementation work begins. This unknown revision was accurate for the original research run. The subsequent integration review verified the report-referenced files against pool main `7c5307f362c99156ad2732ad7224426a7c7eb25e`; see the [pinned Pool source set](#pool-source-set) and [ledger](../RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review).  ([source references](#pool-source-set))

The originating sandbox attachment is not hosted by this repository; this checked-in Markdown file is the preserved repository copy.

**Integration update (2026-11-30):** The examined miner revisions and the statement that PR #61 was a draft describe the report’s research-time snapshot. PR #61 was later merged as `395f3989c641ac26f34ef8088e78c5e3be38b6a2`; current miner main reviewed here is `dd3a88c65c0e48b06878bf22a426fa4f6ea1fc49`. The Pool source files listed below were independently matched to Pool main `7c5307f362c99156ad2732ad7224426a7c7eb25e`; this later check does not rewrite the original research snapshot. See the [research integration ledger](../RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review).

## Executive summary

**VERIFIED SOURCE.** PR #61 materially improves the miner’s reliability evidence model without changing HooHash consensus behavior. The PR introduces process/session correlation, connection and job generations, candidate-to-submit correlation, distinct stale/submitted/rejected/unanswered events, bounded diagnostic retention, escaped job-ID handling, deterministic loopback coverage, reconnect testing, duplicate-prevention coverage, and cooperative-stop profiling. It explicitly preserves the CUDA candidate CPU digest recheck and states that there is no consensus algorithm or CUDA-kernel rewrite in the change.  ([source references](#miner-source-set))

**VERIFIED SOURCE.** The PEPEPOW Lab Pool publishes separate shared Pool and Pure SOLO Stratum endpoints at ports `39333` and `39334`. Its repository states that Pool and SOLO shares, candidates, accounting, and payment records stay isolated. Pure SOLO attributes a valid block to the authenticated finder and follows a finder-specific payout path after the configured SOLO fee; it is not simply another transport endpoint for shared Pool accounting.  ([source references](#pool-source-set))

**RECOMMENDATION / PROPOSED DESIGN.** Automatic failover must therefore remain **same-mode only**. A POOL session may fail over only to configured POOL endpoints, and a pool-based SOLO session only to configured SOLO endpoints. POOL→SOLO or SOLO→POOL automatic failover changes reward/accounting semantics and should require an explicit Owner-approved architecture change rather than being treated as transparent transport recovery. This follows directly from the pool’s separate accounting paths.  ([source references](#pool-source-set))

**VERIFIED SOURCE.** The pool’s miner-facing PEPEPOW difficulty-one target is:

```text
0000ffff00000000000000000000000000000000000000000000000000000000
```

The pool integration guide explicitly warns not to reuse Bitcoin’s conventional Stratum diff-1 baseline and states that the Bitcoin baseline is 65,536 times stricter for this integration. `stratum_ingress.py` defines this value as `STRATUM_DIFF1_TARGET_PEPEPOW_POOL`, aliases it as `STRATUM_DIFF1_TARGET`, and defines `MANUAL_SHARE_DIFFICULTY_WIRE_SCALE = 65536.0`.  ([source references](#pool-source-set))

**ENGINEERING INFERENCE.** Under the normal uniform 256-bit-hash model, if equality with the target is accepted, a target `T` gives success probability `(T + 1) / 2^256` per independent hash and expected work `2^256 / (T + 1)`. Applied to the verified PEPEPOW pool diff-1 target, this is approximately **65,537 hashes per diff-1 share**, not `2^32`. Consequently, miner statistics must derive expected work from the actual PEPEPOW target semantics rather than importing Bitcoin’s `difficulty × 2^32` convention. The exact target rounding/clamping function should still be pinned and vector-tested from the pool source before Codex implementation.

**PROPOSED DESIGN.** Share Doctor should be an evidence-driven state machine rather than a rejection-string heuristic. It should distinguish local verification failure, stale-before-submit, submitted, accepted, explicit known rejection, duplicate, low-difficulty, unanswered, transport failure, and unknown rejection. A timeout or disconnect after a completed send is not evidence of rejection; a rejection without an explicit pool reason remains unknown. This matches the event distinctions PR #61 already introduced.  ([source references](#miner-source-set))

Historical evidence must remain historical. The CPU POOL `992 accepted / 8 rejected`, the four bounded CPU/CUDA POOL/SOLO sessions `37 accepted / 0 rejected` with `22/22` CUDA CPU rechecks, and the continuous RTX 3060 POOL session `258 accepted / 6 rejected / 46 stale candidates / 55,552 hashes / 792.952061 s` are not to be reinterpreted from later localhost fixtures. The six continuous-session rejection reasons remain unknown, exactly as required by the research brief. [source gap: the Owner-supplied research brief is not included in this repository]

## Current implementation audit and Stratum semantics

### Miner state and PR #61

**VERIFIED SOURCE.** PR #61 changes `include/pepepow/offline_stratum_controller.hpp`, `offline_stratum_session.hpp`, `stratum_notify_decoder.hpp`, `tools/offline_stratum_miner.cpp`, `tests/test_live_pool_miner_loopback.py`, profiling tools, GUI integration, and evidence documents. The branch summary states that it adds diagnostics for connection/job generations, candidates, submits, responses, stale work, reconnects, stop reasons, and timing stages.  ([source references](#miner-source-set))

PR #61 explicitly documents that a locally stale candidate, a sent share, a pool rejection, and a submit with no reply are different events. It further states that a rejection lacking an explicit code/reason remains unknown and that a timed-out submit without an observed response is an unknown outcome rather than a rejection. This is the correct basis for Share Doctor’s terminal-state model.  ([source references](#miner-source-set))

The same change records `active_search_us` as time inside CPU search or CUDA kernel execution, while `whole_session_hashrate_hps` divides total processed hashes by complete live-session time. CUDA child startup/wait/cleanup, job preparation, H2D, D2H, kernel execution, CPU candidate recheck, worker execution, and socket polling are also instrumented; the project documentation warns that some intervals overlap and cannot safely be added together.  ([source references](#miner-source-set))

**VERIFIED EXPERIMENT.** PR #61 records Windows 11 native and WSL Ubuntu 24.04 Release builds at `36/36` CTest tests, bounded RTX 3060 CUDA search with full CPU digest recheck, deterministic loopback profiles, and a separate WSL 10-minute CPU soak. It simultaneously states that no live pool was contacted during the PR change, so these deterministic fixtures do not replace historical public-pool evidence.  ([source references](#miner-source-set))

### Actual Pool Stratum dialect

**VERIFIED SOURCE.** The Lab Pool documents its miner protocol as **Stratum V1-style JSON-RPC**. `mining.subscribe` returns the subscription set, `extranonce1`, and `extranonce2_size`; the current reference implementation uses a four-byte extranonce2. `mining.authorize` supports both `WALLET` and `WALLET.WORKER`.  ([source references](#pool-source-set))

**VERIFIED SOURCE.** `stratum_protocol.py` shows the subscription result advertising `mining.set_difficulty` and `mining.notify`, then returning the connection’s `extranonce1` and `extranonce2_size`. The pool’s difficulty notification is JSON-RPC with `id: null`, `method: "mining.set_difficulty"` and `params: [difficulty]`.  ([source references](#pool-source-set))

**VERIFIED SOURCE.** `mining.notify` uses the conventional nine-element shape:

```text
job_id
prevhash
coinb1
coinb2
merkle_branch
version
nbits
ntime
clean_jobs
```

The pool protocol implementation’s `notify_notification()` emits those fields in that order.  ([source references](#pool-source-set))

**VERIFIED SOURCE.** PEPEPOW-specific byte order is important. `format_prevhash_for_stratum()` validates a 64-character hex previous hash, divides it into eight 4-byte words, reverses the bytes **inside each word**, and concatenates the result. A miner or test harness that only copies the Stratum field order but reconstructs the previous hash with the wrong endianness can produce an invalid 80-byte preimage.  ([source references](#pool-source-set))

**VERIFIED SOURCE.** The pool validates an 80-byte PEPEPOW header with HooHash V110. The documented layout is 4-byte version, 32-byte previous hash, 32-byte merkle root, 4-byte `ntime`, 4-byte `bits`, and 4-byte nonce. `stratum_ingress.py` contains the same field offsets in `HEADER80_FIELD_LAYOUT`.  ([source references](#pool-source-set))

**VERIFIED SOURCE.** A Stratum share is not the same thing as a block candidate. The integration guide states that a submit must be checked against the assigned share target and independently against the network target. A pool-target share is an accepted pool share; only a share that also meets the network target becomes a block candidate and proceeds toward the guarded `submitblock` path.  ([source references](#pool-source-set))

That distinction must propagate into miner metrics. “Accepted share”, “accepted work”, “network candidate”, “block accepted by daemon”, and “payout” are separate states and must never be collapsed into a single success count. The pool repository also separates candidate lifecycle and payout/accounting from ordinary share acceptance.  ([source references](#pool-source-set))

### Difficulty and target semantics

**VERIFIED SOURCE.** The pool defines:

```python
STRATUM_DIFF1_TARGET_PEPEPOW_POOL = int(
    "0000ffff00000000000000000000000000000000000000000000000000000000",
    16
)

STRATUM_DIFF1_TARGET = STRATUM_DIFF1_TARGET_PEPEPOW_POOL

MANUAL_SHARE_DIFFICULTY_WIRE_SCALE = 65536.0
```

It also records that the miner-facing PEPEPOW Stratum difficulty uses the pool-difficulty baseline and that the Bitcoin baseline would be 65,536× stricter.  ([source references](#pool-source-set))

**VERIFIED SOURCE.** `_share_accounting_difficulty()` prefers `cached_job.assigned_difficulty` when it exists and is finite/positive, and only falls back to the connection’s current difficulty or a synthetic fallback. This means accounting is already conceptually job-bound rather than simply “whatever the latest connection difficulty is.”  ([source references](#pool-source-set))

**PROPOSED DESIGN.** Codex should formalize that rule into an immutable target snapshot:

```cpp
struct ShareTargetContext {
    uint64_t session_generation;
    uint64_t connection_generation;
    uint64_t job_generation;

    std::string job_id;

    Uint256 share_target;
    double effective_difficulty;
    double wire_difficulty;

    std::string derivation_id;
};
```

The job snapshot should carry the target actually used to verify a candidate. A later `mining.set_difficulty` must not mutate an already-issued job snapshot. Instead, the new difficulty is bound to the job generation for which the protocol/controller determines it applies.

**ENGINEERING INFERENCE.** Expected work should be target-derived:

```text
P(share | T) = (T + 1) / 2^256

expected_hashes(T) = 2^256 / (T + 1)
```

For the verified diff-1 target, `expected_hashes ≈ 65,537`. A **synthetic** effective difficulty of 4 would therefore imply roughly four times that expected work if the target is approximately divided by four, subject to the pool’s exact integer rounding and clamping. This synthetic example is not a benchmark or live-pool observation.

**UNKNOWN / REQUIRES TESTING.** Before implementation, the exact current pool function that converts effective accounting difficulty into miner wire difficulty and target must be pinned from the immutable pool revision. The constants and scaling relationship are verified, but acceptance vectors should test the implementation’s exact integer boundary behavior rather than relying on a prose reconstruction.

### Job generations, clean_jobs, old-job grace, and duplicate handling

**VERIFIED SOURCE.** The pool ingress contains explicit current/previous job handling. `NotifyProbeMetadata` records job ID, previous job ID, replacement state, previous/current prevhash, assigned/previous difficulty, template height, and timing metadata. Submit processing calls `_classify_submit_job_id()` with `current_job_id`, `previous_job_id`, a cached job, and `is_stale_job()`.  ([source references](#pool-source-set))

**VERIFIED SOURCE.** The ingress maintains classification counts for `current`, `previous`, `stale`, `unknown`, and `malformed`. It also declares `SUBMIT_DUPLICATE_WINDOW_SECONDS = 900`, and `SubmitAssessment` contains `duplicate_submit`, rejection detail, target-validation state, candidate possibility, share-hash-validation state, and the diagnostic result.  ([source references](#pool-source-set))

**VERIFIED SOURCE.** Low-difficulty share handling is explicit: when the assessment reject reason is `low-difficulty-share`, the server emits Stratum error code `23` with message `Low difficulty share`. Generic rejection cases may not carry such a specific reason.  ([source references](#pool-source-set))

**PROPOSED DESIGN.** `clean_jobs=true` should be treated as a hard local generation fence. When such a notify is accepted:

```text
receive notify(clean_jobs=true)
        |
        v
increment job_generation
        |
        +--> mark all older generations non-submit-eligible
        |
        +--> stop issuing old nonce leases
        |
        +--> request CPU/GPU cancellation
        |
        +--> reject returned old-generation candidate locally
                 as stale_before_submit
```

A stale candidate stopped locally is not a pool rejection and must not increase the reject denominator.

For `clean_jobs=false`, the miner should not blindly invalidate all previous work, but neither should it invent a grace interval. The controller should keep a **bounded eligible-job set** and permit an older generation only when the actual pool protocol/source proves that job is still acceptable. If grace behavior cannot be established from the pinned implementation, conservative local cancellation is safer than submitting ambiguous stale work.

**PROPOSED DESIGN.** A repeated `job_id` must not imply “same job.” The immutable identity must include a local generation. If the pool emits the same `job_id` with changed prevhash, difficulty, ntime, coinbase, or clean flag, increment `job_generation` and construct a new snapshot:

```text
(session_generation,
 connection_generation,
 job_generation,
 opaque_job_id)
```

The opaque pool job ID is correlation data, not the miner’s sole identity key.

This is especially relevant because PR #61 already hardens JSON quoting and escaped job-ID round trips. The PR regression uses a job ID containing a quote and backslash and verifies that it survives notification parsing, diagnostics, and submission.  ([source references](#miner-source-set))

**PROPOSED DESIGN.** Duplicate prevention should use a local key such as:

```text
session_generation
job_generation
job_id
extranonce2
ntime
nonce
```

The key should become locally reserved before the send operation begins. If the socket write later fails, the terminal event records transport state explicitly; the nonce must not casually be recycled into an ambiguous resubmission.

## Share Doctor and mining statistics

### Evidence-based state taxonomy

The proposed Share Doctor state machine is:

| State | Minimum evidence | Terminal |
|---|---|---|
| `locally_verified_candidate` | Full local digest meets immutable share target | No |
| `local_verification_failure` | Full digest mismatch, invalid preimage or local target failure | Yes |
| `stale_before_submit` | Generation/eligibility fence proves submit is no longer permitted | Yes |
| `submitted` | Complete serialized submit has been written successfully | No |
| `accepted` | Correlated pool response returns success | Yes |
| `rejected_known` | Correlated pool response explicitly identifies a known reason | Yes |
| `duplicate` | Local deterministic duplicate block or explicit pool duplicate response | Yes |
| `low_difficulty` | Local target evidence or explicit pool low-difficulty response | Yes |
| `unanswered` | Submit was sent, but no correlated response was observed before terminal timeout/session close | Yes |
| `transport_failure` | Send did not complete or transport state proves submission was not completed | Yes |
| `unknown_rejection` | Pool rejects but gives no sufficient reason | Yes |

This taxonomy is a **PROPOSED DESIGN**, but it deliberately follows PR #61’s verified distinction between local stale work, submitted work, pool rejection, and unanswered submits.  ([source references](#miner-source-set))

A pool reply of `false` with no usable code/message is `unknown_rejection`. It is not legitimate to infer “stale” merely because a notify occurred shortly before the response. Likewise, an observed connection drop after a write is not sufficient evidence that the pool rejected the share.

### Request and share correlation

Each candidate path should carry a stable correlation record:

```json
{
  "schema_version": 1,
  "session_id": "opaque",
  "session_generation": 4,
  "connection_generation": 7,
  "job_generation": 123,
  "job_id": "opaque pool string",
  "share_correlation_id": "opaque",
  "request_id": 412,
  "worker_kind": "cpu|cuda",
  "nonce": "8-hex",
  "extranonce2": "8-hex",
  "difficulty_effective": 0.48,
  "difficulty_wire": 31457.28,
  "event": "submitted",
  "event_time_us": 987654321,
  "reason_code": null
}
```

The numeric values above are **synthetic examples** only.

PR #61 already establishes the principle by carrying process-scoped `session_id`, monotonic event time, connection/job generations, and `share_correlation_id` through the local candidate→submit→response path.  ([source references](#miner-source-set))

**PROPOSED DESIGN.** Event storage must be bounded. The project already bounds GUI/process diagnostic handling, drops oversized records, keeps a finite visible-event buffer, sanitizes exported records, and rotates a capped temporary spool. Share Doctor should retain that principle: overflow must be counted and observable rather than silently converting an incomplete dataset into apparently exact statistics.  ([source references](#miner-source-set))

### Metric definitions

**PROPOSED DESIGN.**

```text
active_search_hps
    = searched_hashes / active_search_seconds

whole_session_hps
    = searched_hashes / full_session_seconds

difficulty_weighted_accepted_work_hps
    = Σ expected_hashes(accepted_share_target_i)
      / full_session_seconds

reject_ratio
    = rejected_terminal
      / (accepted + rejected_terminal)

stale_candidate_ratio
    = stale_before_submit
      / locally_verified_candidates

submit_response_latency
    = correlated_response_time
      - successful_submit_write_time

job_transition_latency
    = first_search_start(new_generation)
      - notify_receive_time
```

`rejected_terminal` should include known and unknown pool rejections, but exclude unanswered and transport-unknown shares. Otherwise a transient link failure becomes falsely reported as pool rejection.

The accepted-work rate must use **accepted shares only** and target-derived expected hashes. A local candidate that becomes stale before submission contributes no accepted work, and a submitted-but-unanswered share does not become accepted work merely because it met the local target.

Pool-estimated hashrate must be displayed as an **external pool estimator**, not as another representation of the miner’s local active rate. The Lab Pool already maintains pool-side share/activity and hashrate information, but that estimator is driven by accepted-share history and its own windowing.  ([source references](#pool-source-set))

Historical figures must preserve their original denominators and conditions. The later Windows/WSL localhost profiles are separate deterministic measurements and cannot be used as evidence that a historical public-pool bottleneck was solved. PR #61 itself warns that its local profiles do not explain the historical live-pool rate gap.  ([source references](#miner-source-set))

## Scheduling, cancellation, reconnect, and failover

### CPU and GPU nonce leasing

**PROPOSED DESIGN.** CPU and GPU workers should receive independent, non-overlapping bounded leases from a single generation-aware allocator:

```cpp
Lease acquire(WorkerKind kind, uint64_t requested) {
    lock(state);

    if (!current_job.submit_eligible)
        return {};

    Range r = current_job.nonce_allocator.take(
        std::min(requested, policy.max_lease(kind))
    );

    return Lease{
        .session_generation = session_generation,
        .connection_generation = connection_generation,
        .job_generation = current_job.generation,
        .job_id = current_job.job_id,
        .begin = r.begin,
        .end = r.end,
        .snapshot = current_job.snapshot
    };
}
```

The allocator owns uniqueness. Worker backends never independently guess a nonce range.

Before submission:

```text
candidate returned
      |
      v
verify complete HooHash digest
      |
      +--> CUDA candidate?
             |
             +--> mandatory full 32-byte parent CPU recheck
      |
      v
check generation/session eligibility
      |
      +--> no -> stale_before_submit
      |
      v
duplicate reservation
      |
      v
write mining.submit
```

The mandatory CUDA parent CPU recheck is an unchanged architectural invariant. PR #61 explicitly preserves it.  ([source references](#miner-source-set))

### Adaptive batch sizing

**PROPOSED DESIGN.** GPU/CPU batch size should be bounded and adaptive only after correctness is established. A simple controller can use measured transition and cancellation latency:

```text
if recent_job_transition_rate high
   or p95_cancel_latency above target:
       reduce next lease

else if stable_job_age long
        and cancellation latency well below target:
       cautiously increase next lease
```

No tuning may alter arithmetic, target comparison, full-digest verification, nonce uniqueness, or submit-generation checks.

Research 04’s proposed persistent CUDA engine and Research 05’s profiling/optimization work remain separate. In this document they must be treated as **not implemented and not measured by default**. One-shot CUDA remains the baseline/fallback, exactly as required by the Phase II brief. [source gap: the Owner-supplied research brief is not included in this repository]

### Cancellation

For `clean_jobs=true`, cancellation is immediate and generation-fenced.

For `clean_jobs=false`, an old job may continue only while the immutable snapshot remains explicitly submit-eligible under verified pool semantics.

A GPU kernel that cannot stop instantly may finish its bounded lease, but any candidate it returns is checked against the current generation before submit. This converts wasted computation into a locally observed stale candidate rather than a stale network submission.

### Reconnect and unanswered shares

**PROPOSED DESIGN.** A reconnect increments `connection_generation`. Pending requests from the old transport are finalized according to evidence:

```text
request never fully written
    -> transport_failure

request fully written, no reply
    -> unanswered

explicit false/error response
    -> known or unknown rejection

explicit true response
    -> accepted
```

A new connection must not let a response accidentally resolve an old request ID from the previous generation.

Re-subscription may issue new extranonce state. Therefore a reconnect should create a new nonce-allocation domain unless the actual pinned protocol proves continuity. Carrying nonce/extranonce state across an unverified session reset risks duplicate work.

### Same-mode failover

**VERIFIED SOURCE.** Pool and Pure SOLO use distinct endpoints and distinct accounting paths.  ([source references](#pool-source-set))

**PROPOSED DESIGN.**

```text
POOL session
   |
   +--> POOL endpoint A
   +--> POOL endpoint B
   +--> POOL endpoint C

SOLO session
   |
   +--> SOLO endpoint A
   +--> SOLO endpoint B
```

There should be no implicit edge between the POOL and SOLO graphs.

## Deterministic fixtures, acceptance, rollback, and backlog

### Deterministic mock and loopback fixtures

The required test matrix is:

| Fixture | Required evidence |
|---|---|
| rapid job updates | no nonce overlap; superseded generation canceled/fenced |
| `clean_jobs=true` | all older jobs immediately non-submit-eligible |
| `clean_jobs=false` | only explicitly eligible previous jobs remain valid |
| difficulty transition | old snapshot keeps old target; new work gets new target |
| same-ID replacement | generation increments despite identical string ID |
| delayed reply | response resolves exact request/share despite newer notifications |
| generic rejection | becomes `unknown_rejection` |
| known rejection | exact pool code/reason preserved |
| disconnect after send | becomes `unanswered`, not rejection |
| reconnect | old request namespace cannot contaminate new session |
| duplicate | second submit prevented or explicit duplicate preserved |
| malformed JSON | deterministic parser failure, no state corruption |
| escaped ID | quotes/backslashes round-trip exactly |
| nonce exhaustion | no wraparound overlap |
| extranonce rollover | collision-free new work identity |
| cooperative stop | no new leases; bounded termination |
| GPU process failure | failed lease safely retired/recovered |
| deterministic race | scripted notify/candidate/cancel/send interleavings |
| target equality | `hash == target` behavior proven |
| target ± 1 | exact boundary semantics proven |
| prevhash byte order | correct per-word reversal |
| complete header | exact 80-byte preimage fixture |

PR #61 already supplies part of this foundation through deterministic loopback coverage for transitions, difficulty/clean-jobs updates, nonce continuity/exhaustion, reconnects, duplicate prevention, process failures, cooperative stop, and escaped job IDs.  ([source references](#miner-source-set))

### Physical RTX 3060 validation

**PROPOSED DESIGN.** After deterministic correctness passes on Windows 11 and Linux/WSL, bounded RTX 3060 testing should record:

```text
searched hashes
candidate count
full CPU recheck count
CPU recheck failures
stale-before-submit count
submit count
accepted count
known rejection count
unknown rejection count
unanswered count
transport failure count
job-transition latency
old-work cancellation latency
cooperative-stop latency
GPU process failure recovery
nonce lease overlap count
```

The acceptance condition for nonce overlap is exactly zero.

The acceptance condition for CUDA candidate verification is that every submitted CUDA candidate has a matching full 32-byte parent CPU digest recheck.

The physical GPU test must not be used to “explain” historical live-pool reject causes unless a new controlled run produces direct evidence for those causes.

### Historical evidence preservation

The following remain separate historical records from the Phase II brief:

```text
CPU POOL
  accepted: 992
  rejected: 8

Four bounded CPU/CUDA POOL/SOLO sessions
  accepted: 37
  rejected: 0
  CUDA CPU rechecks: 22/22

Continuous RTX 3060 POOL
  accepted: 258
  rejected: 6
  stale candidates: 46
  hashes: 55,552
  elapsed: 792.952061 s
  active: 863.809201 H/s
  whole session: 70.057199 H/s
  accepted work: 31.984824 H/s
```

The six rejection causes remain **UNKNOWN**. No later localhost fixture or WSL profile changes their classification. [source gap: the Owner-supplied research brief is not included in this repository]

PR #61 independently confirms the separate status of later localhost evidence and explicitly says that the historical continuous-pool rejection reasons remain unknown and that local loopback profiles do not explain or replace the older evidence.  ([source references](#miner-source-set))

### Acceptance criteria

The scheduling and Share Doctor implementation should not be accepted until all of these conditions hold:

1. Every candidate references exactly one immutable session/job/target snapshot.
2. CPU and GPU nonce leases never overlap.
3. No deterministic fixture produces an accidental duplicate submit.
4. `clean_jobs=true` prevents every superseded candidate from reaching the network.
5. Same-ID replacement always creates a distinct local generation.
6. Difficulty changes cannot mutate an already-issued snapshot.
7. `hash == target`, `target - 1`, and `target + 1` behavior is vector-tested.
8. Pool wire difficulty and accounting difficulty are recorded separately.
9. Every sent request has request/share/session correlation.
10. Every terminal outcome is mutually exclusive.
11. Unknown rejections remain unknown.
12. Disconnect-after-send does not increment pool rejection counts without an explicit response.
13. CUDA candidates retain full 32-byte CPU recheck.
14. POOL and pool-based SOLO automatic failover remain separate.
15. Event and pending-request retention are bounded.
16. Overflow is counted and observable.
17. Windows deterministic tests pass.
18. Linux/WSL deterministic tests pass.
19. Physical RTX 3060 bounded testing produces zero nonce overlap.
20. Physical RTX 3060 testing produces zero post-fence stale network submissions.
21. Cooperative stop remains bounded.
22. Existing one-shot CUDA remains available as baseline/fallback.

### Rollback strategy

**PROPOSED DESIGN.** Share Doctor should initially be observational. The new state/event model may classify and measure activity before it is allowed to influence scheduling.

If the scheduling layer later causes regression:

```text
disable adaptive scheduling
        |
        v
restore fixed bounded leases
        |
        v
retain generation fencing
retain duplicate prevention
retain full digest verification
retain event correlation
```

Rollback must never remove target correctness, full CPU digest verification, duplicate protection, or job-generation safety merely to recover throughput.

One-shot CUDA remains the recovery baseline if persistent execution from Research 04 is later introduced.

### Prioritized actionable backlog

1. **P0 — Immutable job/target context.** Bind session generation, connection generation, job generation, opaque job ID, header snapshot, effective difficulty, wire difficulty, and share target.

2. **P0 — Terminal submit state machine.** Implement mutually exclusive accepted / known rejection / unknown rejection / unanswered / transport-failure resolution.

3. **P0 — Generation-safe same-ID replacement.** Do not use `job_id` as the sole job identity.

4. **P0 — Generation-aware nonce leasing.** One allocator, independent bounded CPU/GPU leases, no overlap.

5. **P0 — Hard clean-jobs fence.** `clean_jobs=true` must stop old work from reaching submit.

6. **P1 — Target boundary vectors.** Test diff-1, min/max supported difficulty, target equality, target±1, and integer conversion boundaries.

7. **P1 — Wire/accounting difficulty evidence.** Record both values and tie them to the immutable job.

8. **P1 — Bounded duplicate/pending retention.** Finite age/count with explicit overflow counters.

9. **P1 — Reconnect state machine.** Correct pending-request terminal states and new connection-generation domain.

10. **P1 — Same-mode failover.** Partition endpoint configuration by POOL versus SOLO.

11. **P1 — Adaptive batch controller.** Add only after deterministic correctness and transition-latency instrumentation are stable.

12. **P2 — RTX 3060 stress validation.** Rapid job churn, cancellation, GPU failure, long-running resource stability.

13. **P2 — Pool-estimated hashrate comparison.** Treat as an external estimator and compare only over sufficiently long, controlled windows.

14. **Deferred — POOL↔SOLO automatic failover.** Requires explicit Owner approval because it changes mining/accounting semantics.

### Open questions

**UNKNOWN / REQUIRES LOCAL CONFIRMATION.** Capture the exact current `pool-pepepow/main` SHA before Codex begins implementation. The final repository copy of this research should replace `main` pool URLs with immutable commit URLs.

**UNKNOWN / REQUIRES TESTING.** Pin and execute the exact pool effective-difficulty → wire-difficulty → target conversion path, including integer rounding and target clamping. `STRATUM_DIFF1_TARGET` and the `65536.0` scale are verified, but the complete conversion contract should be expressed in deterministic vectors before miner code depends on it.  ([source references](#pool-source-set))

**UNKNOWN / REQUIRES TESTING.** Determine the exact previous-job grace policy for `clean_jobs=false` from pinned `template_jobs.py`/ingress behavior and executable fixtures. The miner should not infer this policy from observed latency.

**UNKNOWN / REQUIRES TESTING.** Verify extranonce2 rollover behavior. The current pool protocol advertises a four-byte extranonce2 size, but collision-free exhaustion and reconnect behavior still need deterministic miner/pool fixtures.  ([source references](#pool-source-set))

**UNKNOWN / REQUIRES TESTING.** Confirm whether a fully written unanswered submit can ever be recovered across a reconnect in the actual Lab Pool protocol. Until proven, session close should terminate it as `unanswered`.

## References

The authoritative Phase II scope and historical evidence are in the attached research brief. [source gap: the Owner-supplied research brief is not included in this repository]

### Miner source set

Miner sources and evidence:

```text
https://github.com/edisontw/pepepow-miner
https://github.com/edisontw/pepepow-miner/pull/61

https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/offline_stratum_controller.hpp
https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/offline_stratum_session.hpp
https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/stratum_notify_decoder.hpp
https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/tools/offline_stratum_miner.cpp
https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/tests/test_live_pool_miner_loopback.py
https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/docs/CUDA_STRATUM_INTEGRATION.md
https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/docs/DEVELOPMENT_STATUS.md
```

The current repository and PR evidence support the examined miner revisions, v0.1.3 diagnostic behavior, full CUDA CPU recheck preservation, and deterministic loopback scope.

### Pool source set

Pool sources:

```text
https://github.com/edisontw/pool-pepepow/tree/7c5307f362c99156ad2732ad7224426a7c7eb25e
https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/docs/pool-integration-guide.md
https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/apps/pool-core/stratum_protocol.py
https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/apps/pool-core/stratum_ingress.py
https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/apps/pool-core/template_jobs.py
https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/tests/test_stratum_ingress.py
https://pool.pepepow.net/
```

These sources establish the separate Pool/SOLO endpoints, Stratum V1-style message shape, four-byte extranonce2, PEPEPOW diff-1 target, wire-scaling constant, 80-byte header layout, current/previous/stale job concepts, duplicate retention, low-difficulty error handling, and separation of share target from network candidate target.

### Core lineage source set

PEPEPOW Core lineage references:

```text
https://github.com/MattF42/PePe-core
https://github.com/MattF42/PePe-core/releases
```

The Core repository identifies PEPEPOW’s current algorithm as HooHash V110 after block 4,354,200, and the v2.9.0.2 release records the HooHash V110 hard-fork transition.
