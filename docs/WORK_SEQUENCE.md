# Engineering Work Sequence

**Updated:** 2026-12-02 (Asia/Taipei), observed main `60fa41c043599162d336b300516865e5494bb085`
**Status authority:** [ROADMAP.md](ROADMAP.md) is the only authority for formal G0–G5 and distribution-gate status. This queue records dependencies, not acceptance.

## Current integration boundary

- PR #61 integrated the v0.1.3 reliability candidate from exact head `5ec451290fb8f48c896108a39a879acc47201d74` as merge `395f3989c641ac26f34ef8088e78c5e3be38b6a2`. Its 19/19 exact-head checks and Codex review passed.
- PR #62 integrated documentation-only v0.1.4 preparation as `2dad37c962d73dce45920418248b6f6362a837b4`. ADR-0001 remains Proposed; merging a design document does not adopt its architecture.
- PR #63 integrated the opt-in Python mock IPC protocol reference at exact head `2bd2d1454dd7f22baf22dc633e366cfe04cfd4e5` as merge `dd3a88c65c0e48b06878bf22a426fa4f6ea1fc49`. Windows 11 Python 3.13.17 focused tests passed 20/20; exact-head Windows Server 2022 and Ubuntu 24.04 jobs passed; Codex review reported no major issue. This is not a C++/CUDA engine or HooHash validation.
- PR #64 integrated the Research 04–07 decision and citation cleanup as docs-only merge `85995d13573c817b836f2d6887d3eb2bc110807e`. Exact-head Codex review completed without findings. It had no CI checks or statuses; no CI pass is claimed.
- PR #65 integrated the pool share-target helper as merge `0e01af9e269b19603831d0ab6d32e56b548c8220`. Its 13 exact-head Actions checks and Windows native target tests passed; Codex Review found no issues. The helper preserves the existing conversion and wire-scaling layers.
- PR #66 integrated the C++ `ICudaSearchEngine` boundary and `OneShotCudaSearchEngine` adapter as merge `7f97ed9a3b52b19c685fca04ec3b8d06ac1a8a0f`. The adapter retains process-per-search execution and both CPU full-digest checks; it is not persistent CUDA. Its three exact-head Actions checks, Windows native contract test, and Codex Review passed.
- PR #67 integrated compact JSON serialization for the localhost submit-latency fixture as merge `09054ad9936f838aa7db3532a7d25d9714bd7dcd`. The 100 ms delayed-response fixture passed locally and Codex Review found no issues. No GitHub Actions checks were created; no CI pass is claimed.
- Research reports 04–07 are present from upload commit `cdf6e05eb1d87426505ed0a782cf61fb3de695dc`. Their decisions and citation limits are in the [research integration review](RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review). ADR-0001 remains Proposed.
- PRs #68–#77 are integrated through main `7fa8b87c8dc466e20f9da3d8c646ebf2bdc9659a`. This work includes Windows process-tree containment, deterministic submit-spacing and summary-metric regressions, incomplete-soak evidence, and C++ bounded IPC framing/protocol, process-supervisor and persistent-session foundations. PR #76 merged as `c17dd402cb2a5aff741c1545815c7a2d8543dc5d` and PR #77 as `7fa8b87c8dc466e20f9da3d8c646ebf2bdc9659a`; each had 4/4 exact-head checks and Codex Review without findings.
- PR #78 merged from exact head `38f7665c98e318d8b3baf26d36e5215975cedb96` as `4b825db66d44db60f998649e6e35776a00aadb92`. All 9 exact-head checks passed; Codex Review found no issues and the review thread was resolved. No workflow retry edit was needed.
- PR #79 integrated the persistent CUDA child and parent-managed deadline/cancellation fixes as `3ec549bd89c18a9a0ef9bdd0e217934833ff9f34`. PRs #80 and #81 added paired-profile and native RTX 3060 evidence as `ff6532b6e8b82ccfce285464a89768b76dbeb250` and `1c4cd84ba4b7b709c1c3a6448e19b72d88d515d2`; they do not change consensus logic or formal acceptance status.
- PR #82 merged as `8b335dc6b00db9be094b1df0111ad6ab332d7270` from reviewed exact head `05425df2f669349f4f30600392760648a5721a79`; all 11 exact-head checks passed and Codex Review found no major issues. It adds the bilingual manual CUDA engine selector, one-shot default, persistent GUI-to-CLI wiring, cache diagnostics, lifecycle profiler and 10-minute RTX 3060 localhost stability evidence. Formal gates remain unchanged.
- PR #83 merged as `4d8b71f10db93403110b3e7e8cd710f89ade73f5` from exact head `e6d7100e1a001874040ecbf4306100ddafb92419`; Codex Review found no major issues and no applicable checks were reported. It adds no-cache input-only Owner bundle preflight and documentation. The [Windows preflight report](VALIDATION_EVIDENCE/G3/windows-v014-owner-input-preflight-2026-12-02.md) records five executable hashes built from source `8b335dc` and limited validation; it is not a final bundle manifest, dependency closure, or license clearance.
- PR #84 integrated the preflight evidence/status update as `60fa41c043599162d336b300516865e5494bb085`; its applicable exact-head check and Codex Review passed without findings. The follow-up generated a local review-only bundle candidate with exact runtime closure, OpenLibm link maps, per-file provenance, SPDX inventory, SHA-256 manifest, and restricted-PATH/relocation smoke. See the [candidate evidence](VALIDATION_EVIDENCE/G3/windows-v014-owner-bundle-candidate-2026-12-02.md). Package-specific compliance is unresolved; do not transfer or release it.
- The focused [resource-safety follow-up](VALIDATION_EVIDENCE/G4/persistent-cuda-resource-safety-2026-12-02.md) passed all 11 CUDA allocation/event failure-injection points, two RTX 3060 persistent helper contract runs, and four MSVC parent/session lifecycle tests. It does not satisfy formal G2/G4 acceptance; process-attributed VRAM and 24-hour observation remain outstanding.
- The merged-main Windows record reports Release native miner CTest 14/14, RTX 3060 focused CUDA CTest 9/9, 10,005 complete 32-byte digest comparisons, one-shot and persistent localhost loopbacks, and retained Windows UCRT64/WSL GPU-free IPC/lifecycle CTest 9/9 each. Two reversed-order paired localhost profiles report workload-specific whole-session rates near 2,216 H/s one-shot and 4,027 H/s persistent; they are not a general speedup claim. See [native validation](VALIDATION_EVIDENCE/G4/persistent-cuda-native-final-2026-12-02.md) and [paired profiles](VALIDATION_EVIDENCE/G4/persistent-cuda-main-paired-2026-12-02.md).
- The WSL localhost-only 24-hour CPU soak is **INCOMPLETE**. The one-shot checker found no profile JSON, the runner and miner were no longer present, and CPU isolation was released. Preserve provenance and do not restart the soak. See the [incomplete soak evidence](VALIDATION_EVIDENCE/G4/desktop-alpha-v013-loopback-cpu-24h-wsl-incomplete-2026-11-30.md); elapsed time, counters, RSS series, stop latency and cooperative-exit result are unknown. This does not pass G1–G5.
- The Windows P0 process-tree cleanup is integrated as `9a0b47825949645bb534399c448f255cbad85eed`. Its focused Windows native matrix passed 11/11 and the repeated grandchild cleanup test passed 20/20 before integration. The old candidate worktree is preserved as historical evidence; do not repeat these tests absent a relevant change.

## v0.1.3 reliability sequence

1. The localhost-only 24-hour CPU soak is recorded as INCOMPLETE from the one-shot checker and preserved provenance. Do not restart it; it does not pass G1–G5.
2. Windows P0 process-tree containment is integrated. Its focused native matrix passed 11/11 and repeated grandchild cleanup passed 20/20 before integration. Do not repeat absent a relevant change.
3. Keep the Owner checklist/evidence current without changing formal gates. Public distribution remains blocked by the separate license-compliance gate.

## v0.1.4 sequence

1. Research source cleanup and the 04–07 decision matrix are integrated in PR #64. The matrix is advisory and ADR-0001 remains Proposed.
2. The share-target helper, fixed 100 ms response fixture, deterministic submit-spacing fixture and summary-timing precision regression are integrated. Local fixtures cover unknown response outcome, reconnect/generation fencing and duplicate prevention; do not revisit the six historical unknown rejections.
3. The immutable C++ engine interface/one-shot adapter and GPU-free bounded IPC, protocol, process owner and persistent-session foundations are integrated through PR #76/#77. The one-shot engine remains the only default path. WSL TSan remains unavailable in this environment and is not reported as passing.
4. PR #78 integrated one-shot CUDA lifecycle timings through `search_metrics`, separating host steady-clock wall intervals from CUDA-event elapsed time and keeping values unavailable for legacy helpers. The RTX 3060 bounded-search check passed with complete CPU digest recheck; these timings remain diagnostic, not a formal performance gate.
5. Persistent CUDA is integrated and remains opt-in; one-shot remains the default. `SearchDeviceResources` owns the CUDA context selection, bounded device buffers and events through RAII, and the one-entry matrix cache keys the normalized full header, algorithm/build identity, and device/context identity. Persistent requests retain immutable work, generation fencing, bounded batch cancellation, stale-result discard, and both helper-side and parent-side pinned-Core full-digest verification. Merged-main correctness and benchmark evidence is summarized above; do not rerun the unaffected full parity corpus.
6. The merged Desktop Alpha candidate adds a manual CUDA engine-mode selector, explicit CLI protocol argument, bilingual persistent/cache status, and settings persistence. Local Windows UCRT64 GUI CTest passed 30/30, including GPU-free persistent-mode fake-CLI sessions in English and Traditional Chinese. The candidate also adds test-only allocation/event failure injection; an RTX 3060 Release test exercised all nine buffer-allocation and both event-creation failure points and verified cleanup counters (11/11), then the existing persistent cache/KAT contract passed 1/1. These results do not change G2/G4 status.
7. The detached Windows launcher completed its 10-minute minimum RTX 3060 persistent localhost stability session. It recorded 4,613 search metrics, 4,612 matrix-cache hits/1 miss, 61 process and 62 process-tree resource samples, cooperative stop-file exit, CUDA event/buffer teardown, and post-exit confirmation that all retained descendants were dead. WDDM process-attributed VRAM remained unavailable; device-wide samples were not substituted. See the [10-minute stability report](VALIDATION_EVIDENCE/G4/persistent-cuda-desktop-alpha-10m-2026-12-02.md). Fresh Release validation passed native CTest 14/14, bilingual GUI mock smoke, RTX 3060 cache/KAT 1/1, 11 allocation/event failure injections, and four focused MSVC parent/session tests; details are in the [input preflight](VALIDATION_EVIDENCE/G3/windows-v014-owner-input-preflight-2026-12-02.md) and [resource-safety report](VALIDATION_EVIDENCE/G4/persistent-cuda-resource-safety-2026-12-02.md).
8. The Windows Owner bundle builder now produces a local review-only candidate with exact runtime closure, source/build provenance, Qt SBOM and package license texts, a SHA-256 manifest, and restricted-PATH plus relocation smoke. All 54 x64 PE modules resolved and all 140 manifest entries passed. See the [candidate report](VALIDATION_EVIDENCE/G3/windows-v014-owner-bundle-candidate-2026-12-02.md). Package-specific Qt, custom bzip2/libpng, GCC runtime and OpenLibm member review is still required before Owner transfer; Owner GUI acceptance remains open. Keep one-shot as default, persistent opt-in, formal gates unchanged, and the historical 24-hour soak INCOMPLETE. Reserve a separately supervised 24-hour run for final acceptance; do not restart the historical soak.

## Cross-platform and release work

Stage native Linux CLI/compiler, GUI and process-containment validation after the Windows P0 boundary is stable. Do not claim Linux CUDA support without a native compiler/runtime/device run. AMD remains deferred without physical-device evidence. Long-duration stability, Owner GUI acceptance, G1–G5 and Distribution License Compliance remain separate items in [ROADMAP.md](ROADMAP.md) and [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).

## GPU throughput development plan

**Execution record, 2026-12-23.** Stage 1 source and artifact boundaries are
recorded in [the local evidence report](VALIDATION_EVIDENCE/G4/gpu-throughput-stage1-20261223.md).
The [public evidence export](VALIDATION_EVIDENCE/G4/gpu-throughput-public-evidence-20261225.md)
documents redacted machine identifiers and the original evidence hashes.
**Stage 2 and 3 execution.** The opt-in FP64 lookup passed the frozen
full-digest comparison. The corrected stage 3 candidate passed bounded and
persistent contracts. Two corrected-binary pairs per mode stayed within the
2% whole-session regression limit. The persistent session gain was small and
negative. The one-shot results varied in sign. See the
[stage 2 evidence](VALIDATION_EVIDENCE/G4/gpu-throughput-stage2-20261223.md) and
[stage 3 evidence](VALIDATION_EVIDENCE/G4/gpu-throughput-stage3-20261223.md).
The strict default and formal gates remain unchanged.

**Stage 4 preliminary analysis.** The original profiles and offline compiler
resource reports identify the digest kernel as the largest steady-state
interval. Corrected-helper session pairs are now recorded, with no consistent
whole-session gain. Nsight Compute is available in a separate D drive directory.
The non-administrator counter query was denied. The Owner approved one revised
collection, which stopped at read-only preflight when idle utilization reached
18% against the 15% limit. The [profiler readiness
record](VALIDATION_EVIDENCE/G4/gpu-throughput-stage4-20261224.md) covers the
static analysis and both stop receipts. The 2026-12-25 offline supervisor
review added single-use claims and dependency identities. All recorded
proposals remain stopped. See the original
[stage 4 evidence](VALIDATION_EVIDENCE/G4/gpu-throughput-stage4-20261223.md).
**Stage 5 CPU assessment.** A conditional Q28 certificate with whole-nonce
fallback matched the frozen million and the separate holdout. GPU term
equivalence and fallback cost remain unverified. Stage 5 is pending its
performance criteria. See the
[stage 5 evidence](VALIDATION_EVIDENCE/G4/gpu-throughput-stage5-20261223.md).

**Stage 6 decision.** Raw Q22 and Q24 remain unsuitable for submission. The
conditional guard cost and stopping rule are recorded in the
[stage 6 decision](VALIDATION_EVIDENCE/G4/gpu-throughput-stage6-20261223.md).

**Stage 7 local decision.** The corrected helper improved active rates but
showed no consistent whole-session gain. Hardware profiling remains open and
promotion remains NO-GO. See the
[stage 7 decision](VALIDATION_EVIDENCE/G4/gpu-throughput-stage7-20261223.md).
The
[corrected-helper follow-up](VALIDATION_EVIDENCE/G4/gpu-throughput-corrected-followup-20261223.md)
records two pairs per mode. The separate
[retry history](VALIDATION_EVIDENCE/G4/gpu-throughput-retry-proposal-20261223.md)
records the preflight abort after a background change.

**Planning snapshot** 2026-12-24, Asia/Taipei. Stage 2 and corrected Stage 3 measurements are recorded in the linked evidence. The latest Stage 4 work added static disassembly and a proposed counter collection. No profiling workload, pool session, hardware adjustment or release action was performed. [ROADMAP.md](ROADMAP.md) remains the authority for formal gates and distribution status.

### Baseline and evidence boundaries

- Local checkout `D:/Dev/pepepow-miner` was on `codex/windows-ui-maintenance-20261222` at `c588011dd2c9162d78efab2bf7465b57ca3b447c`, equal to local `main` at inspection. The working tree already contained uncommitted UI, transport, CUDA and documentation changes. Their contents remain outside this plan's baseline claims. No worktree or branch was created.
- The committed CUDA path in `tools/gpu/cuda_hoohash_digest_stage.cu` uses FP64 matrix values, the existing transform and selector, and full digest handling. The committed GUI presents one-shot as the default and persistent CUDA as experimental. Persistent mode reuses a child and a bounded matrix cache. The working copy also has pre-existing cache/preparation and Windows oracle-launch changes. The source inspection does not identify the executable the Owner actually ran.
- The R08 CPU and native `sm_86` studies live in local Git objects. The research tip `d41db20a67ddb5861c33f5a07fbb4ccc67cf6d66` is not an ancestor of the inspected HEAD. It includes the CPU handoff at `604531882d615cd3a7bc260bc6e9fa9a269501a1` and research-only CUDA variants. The mainline [R08 research report](research/08_HOOHASH_V110_MIXED_PRECISION_AND_ADVANCED_ACCELERATION.md) is an analysis document. Its proposed speed tiers are unverified objectives.
- Read the retained detailed reports with `git show d41db20a67ddb5861c33f5a07fbb4ccc67cf6d66:docs/research/R08_CODEX_HOST_HANDOFF.md`, `git show d41db20a67ddb5861c33f5a07fbb4ccc67cf6d66:docs/research/evidence/r08/million-nonce-precision-2026-12-11/README.md`, and `git show d41db20a67ddb5861c33f5a07fbb4ccc67cf6d66:docs/research/evidence/r08/cuda-sm86-mixed-precision-2026-12-11/README.md`. These paths belong to the research commit.
- The pinned independent reference was Core `bc08108ceccd957c79040dc7fedc1d56d8d47f97` with OpenLibm `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`. The CPU P0 report records five KATs and 100,000 round-two full digests. CPU P1 records 1,000,000/1,000,000 strict FP64 matches on a frozen synthetic corpus of 400 headers, including 10 historical and five known-failure headers. The corpus covers nonce low bytes and uint32 boundaries. Earlier system-libm comparisons have a different reference and overlapping inputs.
- CPU P1 recorded 108 Q20, 30 modular Q22 and five Q24 mismatches per million. Q28 RNE and the tested whole-nonce and row-local fallback variants had zero observed mismatches. The whole-nonce tier used Q22 for 998,057 cases, Q28 for 1,911 and FP64 for 32. The certificate and exceptional-input behavior remain unproven for arbitrary inputs. A CPU recheck of returned GPU candidates cannot recover candidates the GPU failed to return.
- The native RTX 3060 `sm_86` report records eight 10,000-nonce parity variants. Its million-case FP64 LUT plus zero-skip replay reports zero full-digest mismatches. Q22 and Q24 each missed one positive at both the 4-bit and 8-bit synthetic target thresholds. The 12-bit sample had 250 positives. The report's Q28 plus LUT/zero-skip and adaptive variants also show zero observed mismatches. These observations cover the recorded corpus and target ladder.
- Eight alternating-order, 10,000-digest pairs reported FP64 LUT plus zero skip at a +4.055% median paired CUDA-event pipeline delta, zero skip alone at +3.036%, and Q28 plus LUT/zero skip at +3.410%. Q28 alone was +0.009%, Q22 plus LUT +0.587%, Q24 plus LUT +0.469%, and adaptive Q22/Q28 fallback −46.887%. BLAKE3 midstate and integer-selector additions showed +0.006% and −0.085% against the FP64 LUT path. The 800-segment million-case FP64 LUT replay reported 75,316.66 event-pipeline digests/s. Different batch boundaries change the measured rate.
- The research report's local artifact audit records different device/oracle hashes for the million replay and later paired summaries. The older runner hashed paths at summary time. The later runner adds before/after identity checks. Treat the exact binaries used in each older repetition as unresolved until reconciled. Source, compiler flags, corpus and executable identity must accompany any future comparison.
- [The mainline paired localhost profile](VALIDATION_EVIDENCE/G4/persistent-cuda-main-paired-2026-12-02.md) recorded approximately 2.20–2.24 kH/s one-shot and 4.03 kH/s persistent whole-session across two reversed-order 12-second pairs, with one worker, 512 nonces per search and batch size 128. The active search rates were approximately 5.02 kH/s in both modes. No candidates were returned in those profiles. These are workload-specific session observations.
- The Owner's later screenshot showed 3.34 kH/s active, 82.30 H/s whole-session and 19.68 H/s accepted work, with a separately reported pool estimate of 1.83 MH/s. The pool's worker, averaging window and difficulty normalization were not independently verified. No conversion between these values is established.

### Measurement rules

Use [BENCHMARK_PROTOCOL.md](BENCHMARK_PROTOCOL.md) for timing boundaries. Keep each numerator, denominator, unit, workload and source identity with the result.

| Quantity | Interpretation |
| --- | --- |
| Exact implementation improvement | Less work or better reuse while preserving the consensus digest for every input. Verify full 32-byte output against the pinned independent oracle. |
| CUDA event pipeline rate | Digests divided by the documented device-event intervals. The R08 harness includes preparation, matrix/LUT generation and digest events, with host setup, transfers, oracle and output excluded. Intervals can include device idle while the host queues work. |
| Active search rate | Completed hashes divided by the documented active-search duration. Record the treatment of overlapping workers. |
| Whole-session rate | Completed hashes divided by the miner session timer. Record startup, waits, retries, cancellation and teardown boundaries. |
| Accepted work and pool estimate | Accepted work is difficulty-weighted pool work using the local reported window. A pool estimate uses the pool's own worker and time window. Capture difficulty, window and units before comparing. |
| UI display | Reports the selected event-derived values and their labels. Preserve existing Windows GUI behavior. Display changes alone cannot establish a compute gain. |

### Prioritized stages

The following PASS and NO-GO criteria are proposed development decisions for future authorized work. They leave all formal gates unchanged. Each stage keeps the existing strict path available for rollback.

#### 1. Freeze evidence and comparison boundaries

- **Depends on** the inspected local HEAD, dirty-file inventory, R08 reports and mainline paired report.
- **Output** a source and artifact manifest for the future candidate, including exact source state, relevant uncommitted changes, toolchain and flags, oracle pins, corpus hashes, binary hashes captured before and after execution, device identity and timing scope. Record unknowns and the Owner's actual executable identity if supplied.
- **PASS** when the proposed comparison has traceable inputs and distinct stage, session and pool metrics. **NO-GO** for a speed claim when identities or denominators cannot be established.
- **Stop and rollback** preserve the existing working tree and original receipts. Use the committed source as a reference only where its identity is established.

#### 2. Prioritize exact FP64 LUT plus zero skipping

- **Depends on** stage 1 and the R08 research implementation. This is the strongest recorded exact-path improvement in the paired device study. The +4.055% result is a screening lead for that workload.
- **Output** a separately selectable implementation proposal that precomputes the simple-branch terms and skips only contributions known to be zero. Preserve selector updates, operation order, FP64 rounding and exceptional behavior. Include the LUT's 512 KiB storage and 32 KiB matrix in the resource budget.
- **PASS** requires full-digest agreement with the pinned oracle on KATs, saved failures, boundary inputs and the frozen corpus for the changed binary. For performance promotion, propose at least eight alternating-order matched pairs, a median paired gain of at least 3% and positive deltas in at least six pairs.
- **NO-GO** on any digest mismatch, unbounded storage, invalid artifact identity or a result below the proposed performance threshold. Preserve the failing inputs. Keep the strict path selected and retain the candidate for diagnosis only.

#### 3. Establish end-to-end benefit and cache behavior

- **Depends on** a stage 2 candidate with exactness evidence. Start with the existing one-shot and persistent implementations, including current cache and generation fencing.
- **Output** a bounded offline comparison of active-search and whole-session rates, startup, job changes, cache hits and misses, transfer, child wait, CPU candidate recheck and cancellation. Compare like-for-like nonce counts, batch sizes and job-change schedules. Keep nested timing intervals separate.
- **PASS** requires exact returned candidates, correct cache invalidation on changed work or device/build identity, bounded cancellation and cleanup, and no greater than 2% whole-session regression against the matched strict baseline. A session gain must be demonstrated before advertising one.
- **NO-GO** on stale work, missed candidates, leaks, cancellation regression against the existing contract or a session regression above the proposed limit. Revert to the existing strict engine and cache behavior.

#### 4. Profile the remaining exact-path bottlenecks

- **Depends on** stage 3 showing where time is spent. The R08 kernel reported 80 registers/thread, 688 local stack bytes/thread, zero reported spill loads/stores and 50% theoretical occupancy on `sm_86`. Actual occupancy, cache behavior, stalls and energy remain unmeasured. The [current profiler readiness record](VALIDATION_EVIDENCE/G4/gpu-throughput-stage4-20261224.md) covers the permission error and new background clients.
- **Output** a ranked list of measured bottlenecks and one isolated candidate at a time. Consider memory layout, reuse and scheduling only where the profile supports them. The historical BLAKE3 midstate reduced preparation registers from 72 to 40 with a noise-level pipeline delta. The integer selector also showed no useful gain.
- **PASS** requires the stage 2 full-digest and paired-rate criteria, plus stage 3 session and lifecycle criteria for changes that affect integration. Report actual and theoretical occupancy separately.
- **NO-GO** when the bottleneck is unmeasured, the gain stays within noise, resource use exceeds the agreed budget or correctness changes. Remove the isolated variant and return to the last accepted exact path.

#### 5. Assess Q28 with a defensible error bound

- **Depends on** the exact path and R08 numerical edge cases. Q28 RNE had zero observed CPU mismatches on the frozen million cases. The combined GPU Q28/LUT/zero-skip result includes changes beyond precision.
- **Output** a bounded numerical analysis of rounding, branch thresholds, integer conversion, range and exceptional values. Specify an exact fallback for every input outside the proven region. Keep the consensus definition and strict reference unchanged.
- **PASS** requires a sound bound or equivalent proof for the claimed region, complete digest agreement on the frozen and independent adversarial holdout cases, zero missed candidates on the target ladder, and the stage 2/3 performance criteria including fallback cost.
- **NO-GO** on an unclassified boundary, unsupported input, missed candidate or unproven region without fallback. Retain Q28 as research-only and select the exact path.

#### 6. Keep Q22 and Q24 conditional

- **Depends on** a credible stage 5 bound and evidence that a cheaper guard can reduce total work. Raw Q22 and Q24 already produced 30 and five mismatches in the frozen corpus. The recorded adaptive fallback was substantially slower.
- **Output** a costed proposal for a guard and strict fallback, including worst-case fallback frequency, branch and integer-boundary handling, and full candidate recall. Scope any future work to a separately selectable research variant.
- **PASS** requires zero uncaught mismatches or missed candidates, a sound guard across the claimed input domain, and the same paired and session gains after guard and fallback overhead.
- **NO-GO** if the guard cannot establish safety or the full cost fails the performance criteria. Retire that variant and keep FP64. Raw approximate outputs remain unsuitable for submission.

#### 7. Prepare a decision and rollback package

- **Depends on** evidence from any future stages that the Owner authorizes. Preserve the Windows GUI, existing resource controls and strict default.
- **Output** a local decision record with exact artifacts, full-digest results, paired and session measurements, limitations, resource observations and a tested rollback procedure. Keep release and distribution decisions separate.
- **PASS** for an internal recommendation requires reproducible evidence and a reversible selection of the candidate. **NO-GO** if evidence is incomplete or any preceding safety condition remains open. Formal gate status and private handoff HOLD remain unchanged.
- **Stop and rollback** restore the strict implementation and existing engine selection. Any later live pool test, hardware work, release or distribution requires its own authorization.

Before any future GPU execution, follow the existing resource rules and use a bounded duration and current background-client baseline. Do not stop other workloads or change clocks, voltage or power settings. The approved Stage 4 collection and the read-only retry check both exceeded the 15% idle limit. The [readiness record](VALIDATION_EVIDENCE/G4/gpu-throughput-stage4-20261224.md) links both stop receipts.

### Stage 4.1 and Stage 8, 2026-12-25

The Owner-approved Stage 4.1 attempt paused when another GPU compute client
appeared during the 30-second preflight. No hardware counters were collected.
The Stage 8 exact reduction-outline candidate passed 10,005 full-digest
comparisons at each of 64, 128 and 256 threads per block. Its compiler register
count fell from 80 to 63, but the existing LUT was faster in the two isolated
digest pairs. The outline's median whole-session change against strict was
−1.18% in short localhost profiles. Promotion remains NO-GO and strict stays
the default.

The CPU-only hybrid probe passed 10,000 full-digest comparisons with no
observed fallback. Its bound depends on the stated binary64 assumptions.
GPU hybrid correctness and fallback cost remain unverified. See the
[Stage 4.1 and Stage 8 report](VALIDATION_EVIDENCE/G4/gpu-stage8-20261225.md)
and [machine-readable evidence](VALIDATION_EVIDENCE/G4/gpu-stage8-20261225.json).
The next useful hardware step is a separately approved counter capture on an
idle GPU. Further optimization should preserve full-digest parity and demonstrate
repeatable whole-session gain before any default change.

The [session wait follow-up](VALIDATION_EVIDENCE/G4/gpu-session-wait-20261225.md)
found a Windows polling delay in CPU-only experiments. A loopback-only,
default-off completion-notification candidate improved short CPU session rates.
The follow-up used the same strict CUDA helper to test the candidate on GPU.

The [approved GPU follow-up](VALIDATION_EVIDENCE/G4/gpu-session-wait-gpu-20261225.md)
measured a +13.63% median whole-session change in two short reversed pairs
using the same strict CUDA helper. The notification candidate remains a
loopback-only research target. Longer comparisons and network response tests
need separate validation before a default change can be considered.

The [Windows socket-event research](VALIDATION_EVIDENCE/G4/socket-event-wait-cpu-20261225.md)
preserves the short CPU session gain while reducing observed cancellation
latency. A separate loopback-only target is available for an Owner-approved
extended GPU comparison.

The [extended socket-event GPU comparison](VALIDATION_EVIDENCE/G4/socket-event-wait-gpu-20261225.md)
completed two reversed ten-second pairs at each of 64, 128 and 256 batch sizes.
Whole-session median paired gains were +10.19%, +14.38% and +25.00%.
Job replacements passed in the local probe. The 256-batch replacement median
and stop-to-exit observations warrant a longer stress test. Keep the candidate
default-off and Stage 7 NO-GO pending further evidence.

The [batch 256 stability comparison](VALIDATION_EVIDENCE/G4/socket-event-stability-gpu-20261225.md)
completed two reversed 60-second pairs and 100 burst rounds per miner.
The median whole-session gain was +24.77% with comparable observed burst
latency. An opt-in integration review is warranted. Production stability and
default selection remain unverified.

#### Socket-event opt-in review and PR #91 summary

The Windows research target registers `FD_READ | FD_CLOSE` after handshake on
the session's nonblocking, single-reader socket. The worker signals completion.
The session thread owns reads and job-generation checks. It cancels the worker
when needed and joins it before destroying the wait object. The wait unregisters events and
closes its handles before the caller closes the socket. Reconnect creates a new
socket and wait object. A failed registration or reset fails the research session
closed. A socket error or incomplete frame follows the existing disconnect path.
The one-millisecond timeout also bounds observation of a failed completion signal.
Partial frame reads can still occupy the session thread until the existing frame
deadline or stop request, so this is not a hard cancellation latency guarantee.
See [Microsoft's WSAEventSelect documentation](https://learn.microsoft.com/en-us/windows/desktop/api/winsock2/nf-winsock2-wsaeventselect)
for nonblocking mode and notification reenabling semantics.

The minimum reversible integration proposal is to retain the current production
`socket_ready(socket, 1)` path and add an explicitly selected Windows wait
strategy at the same search-loop boundary. Keep the existing single reader,
generation checks, cancellation and join ordering. Scope the event object to
one connected socket and destroy it before close. If initialization fails, report
the reason and use the existing wait path only after successful cleanup. Treat
runtime socket errors as transport failures. Keep Linux on the existing path.
The Winsock event implementation has no Linux validation. The existing separate
research target remains default-off and rejects non-127.0.0.1 primary and fallback
hosts before connection. No production selection, network scope or UI was added.
Any later production opt-in requires separate authorization and validation.

For the PR review description, separate the two results. The Stage 8 reduction
outline used 63 versus 80 compiler-reported registers, but lost to LUT in both
isolated digest pairs and changed whole-session throughput by −1.18% versus
strict. The socket-event change leaves the kernel unchanged. Two reversed
60-second batch-256 pairs reported +24.77% median whole-session gain and −0.26%
active-search change. Backend-minus-worker time fell from 15.82–15.96 ms to
0.32–0.33 ms per search. Each variant completed 100 local burst rounds with no
observed stale submission. These are bounded localhost measurements and do not
establish production stability or pool throughput. See the
[Stage 8 report](VALIDATION_EVIDENCE/G4/gpu-stage8-20261225.md) and
[socket-event evidence](VALIDATION_EVIDENCE/G4/socket-event-stability-gpu-20261225.md).

The CPU-only review added a compile-time guard, accurate research help and CLI
isolation checks. Native Windows tests passed for completion, read notification,
previously consumed data and graceful peer close. Local CPU checks also passed
three burst replacements, subscribe/authorize failures, two reconnect accounting
cases and cooperative stop. The test results apply to the reviewed source and
do not replace hardware validation. Next acceptance requires explicit opt-in
selection and observable setup fallback, Windows failure-injection and integration
tests for reconnect and shutdown, Linux baseline regression tests, and separately
approved longer GPU validation. Stage 4.1 counters remain unmeasured, Stage 7
remains NO-GO, Q28 remains research-only, and Q22/Q24 remain paused.
See the [R08 provenance review](RESEARCH_LEDGER.md#r08-stacked-draft-provenance-review).

### Stage 9 socket-event integration, 2026-12-25

The live CLI now offers `--socket-wait poll|event`. Poll remains the default.
Event mode is Windows-only and confined to literal `127.0.0.1` endpoints.
Linux uses poll and reports the unsupported request. Initialization or reset
failure falls back after event detachment. A failed detachment closes the
session. The [CPU validation](VALIDATION_EVIDENCE/G4/socket-event-optin-cpu-20261225.md)
records fault injection, reconnect, cancellation, shutdown and handle checks.
No production pool was contacted and no new GPU result is claimed.

#### Host candidates

The persistent helper already keeps device allocations and caches the 32 KiB
matrix for the immutable job. `runBoundedSearch` splits work into physical
batches of at most 256. The parent sends one correlated request and checks
connection and job generations before accepting a result. The helper currently
records and synchronizes CUDA events and uses synchronous copies. These host
intervals can overlap device work and do not measure GPU idle time directly.

1. Compare logical windows of 256, 512 and 1024 while keeping the physical
   limit at 256. The [CPU planning model](../tools/research/host_batch_plan.py)
   checks partition boundaries and generation/cancellation gates. A larger
   logical window alone does not reduce IPC or synchronization. An independent
   candidate would need a bounded helper request and cancellation checks at
   each physical boundary. Measure throughput and cancellation together.
2. Instrument parent dispatch, helper receipt, preparation, copies, event wait
   and response delivery with correlated monotonic intervals. Separate cold
   startup from warm requests and cache hits from misses. Retain the existing
   persistent worker and CPU candidate recheck.
3. Evaluate double buffering only after the single-window trace. Use separate
   buffers and generation identities, cap in-flight work, discard superseded
   results, and drain before reuse or shutdown. Evaluate explicit CUDA streams
   and asynchronous copies as a separate candidate with pinned-memory lifetime
   and event dependencies. Adaptive sizing remains deferred until bounded
   fixed-size cancellation data exists.

The model establishes no throughput gain. Physical batches above 256 require
separate buffer, IPC and cancellation review. The separate Stage 9 research
miner and strict helper now permit up to 1024 physical nonces. Both are opt-in
build targets, the miner is restricted to literal loopback, and the production
limit remains 256. The existing allocation sizes follow the requested capacity.
Cancellation is checked at physical boundaries, so larger batches require
measured cancellation and replacement latency before any promotion. The
strict kernel and its floating-point flags are unchanged.

#### Kernel research

The 64 by 64 loop carries `product` and `sw` through each column. The next
branch depends on the previous transform, limiting independent FP64 scheduling.
The local `vector[64]` and `scaled_values[32]` and the nonlinear reduction call
are candidates for lifetime and local-memory inspection. The existing LUT
already reuses simple-branch products. Preserve operation order and precise
flags. Evaluate array lifetime changes, then bounded unrolling, then launch
configuration independently. The 63-register outline lost to LUT in both
isolated pairs, and its whole-session result was −1.18%. Register count alone
does not establish occupancy or a speedup. Stage 4 counters remain unavailable
and can be collected independently. Q28 stays research-only and Q22/Q24 stay
paused. Stage 7 remains NO-GO.

#### Consolidated GPU acceptance

Request one Owner-approved local-only window of at most 600 seconds including
preflight. Allocate 30 seconds to idle sampling, up to 90 to full-digest parity
and setup, 120 to two reversed 10-second pairs for each ready batch size,
120 to two 60-second stability runs, 90 to dense updates and cancellation,
and 150 to teardown and bounded overhead. The [acceptance supervisor](../tools/research/gpu_stage9_acceptance.py)
compares poll and event at 256, then compares event 512 and 1024 independently
against event 256. It uses the same 1024-nonce logical window for each profile.
The [batch parity check](../tools/research/stage9_batch_parity.py) compares
10,000 full digests per larger batch size across two templates and nonce
boundaries. Skip unimplemented candidates and
stop at the overall deadline. Require 10,000 full digests per changed kernel
against the pinned Core/OpenLibm oracle before throughput comparisons. Test
the formal opt-in and poll with identical strict engine, headers and settings.
Record active and whole-session H/s, variation, cancellation p95 and maximum,
replacement latency, stale results, temperature, power and VRAM. Record host
gaps and CUDA event intervals separately. Actual device idle time remains
unknown without suitable profiling.

Require a 30-second idle average at or below 20%. Stop for sustained utilization
above 35%, competing GPU compute or AI inference, safety errors, stale submission,
or the time limit. Preserve system settings and other services. No administrator
session, public pool or release is in scope.

#### Acceptance result, 2026-12-26

The [local evidence](VALIDATION_EVIDENCE/G4/stage9-batch-acceptance-20261226.json)
records a stopped run. One-shot strict parity passed 10,000 complete digests
for each of 512 and 1024. Two reversed 10-second production poll/event pairs
at 256 showed a median +14.28% whole-session and +0.23% active throughput.
The first persistent 512 profile failed, so stability, cancellation and larger
batch throughput were not measured. The decoder still enforced 256 and rejected
the helper result. Its explicit research limit was corrected and covered by
Windows and Linux CPU tests. The corrected binary has only been compiled.
At that point, any further GPU run needed fresh Owner approval. Poll remains the default and
larger batches remain research-only. Stage 7 remains NO-GO.

### Stage 10 — batch audit and production adapter

The [CPU-only audit](../tools/research/stage10_timing_audit.py) checks the ten
retained profile identities against the focused evidence and reconciles nonce
counts and both rate denominators. Run it with the local raw profile directory
and `docs/VALIDATION_EVIDENCE/G4/stage9-focused-acceptance-20261226.json`.
The raw files remain in `build/stage9-next-20261226/gpu-focused-acceptance` on
the measurement host. Missing or sampled-out metrics cause the audit to fail.

| Physical batch | Median whole H/s | Median active H/s | Event µs/nonce | Approx. event ms/physical batch | Digest grid/block |
| --- | ---: | ---: | ---: | ---: | --- |
| 256 | 9,081 | 9,751 | 102.55 | 26.20 | 2 × 128 |
| 512 | 15,934 | 19,327 | 51.74 | 26.47 | 4 × 128 |
| 1024 | 32,031 | 38,316 | 26.10 | 26.69 | 8 × 128 |

These are medians of the short profile summaries. Each logical search covers
1024 nonces, split into four, two or one physical launches when completed.
The final cancelled search can contribute completed batches. The helper reuses
its allocated buffers and the job matrix across physical batches. Matrix setup
is separately timed on a cache miss. The CUDA event encloses input preparation,
digest execution, candidate-count reset and collection. Host copies and waits
can overlap that interval. Active H/s divides completed hashes by the sum of
those event intervals. Whole-session H/s divides by elapsed session wall time.

Across the short profiles, 256/512/1024 completed 376,576/329,728/661,504
nonces in 1,471/644/646 physical batches respectively. These counts include
the final completed batches of cancelled searches. Each nonce produces one
32-byte digest. The profiles have different durations and counts, so compare
rates and paired percentages rather than aggregate hashes.

The larger grid processes more nonces per roughly equal event interval.
Batching and launch/synchronization amortization are supported by the recorded
boundaries. The evidence does not isolate pure FP64 kernel time, host cost or
GPU idle time, so their individual contributions remain unknown. The paired
whole-session gains were +75.44% and +252.85% for 512 and 1024. The logical
windows, strict helper and timing definitions match across pairs. These results
do not establish production or pool throughput.

Windows persistent searches accept explicit `--cuda-batch-size 512` or `1024`.
The Windows CLI default is 256, including when the option is omitted. The
previous CLI default was 128 with a 256 maximum. Linux retains its prior
default and limit. One-shot searches remain capped at 256.
Socket-event waiting remains loopback-only and opt-in, with poll as default and
its existing fallback. The parent rechecks full digests and rechecks generations
after CPU verification. No strict kernel arithmetic changes are included.

Native CPU-only CTest passed 23/23 on Windows and 21/21 on WSL/Linux.
The adapter used a synthetic framed helper with eight frozen full-digest KATs.
The pinned Core/OpenLibm oracle independently matched all eight. Tests covered
large frames at the uint32 boundary, corrupted final digest bytes, failed
startup, cancellation, shutdown and generation changes during recheck. The
strict CUDA helper compiled with CUDA 13.3 for SM 86 without device execution.
These checks do not verify production GPU output or throughput.

Before promotion, request a separate local GPU window of at most 600 seconds.
Budget 30 seconds for idle sampling, 120 for parity and startup, 120 for reversed
paired profiles, 180 for three 60-second stability runs, 90 for dense updates
and 60 for teardown. Require 10,000 full digests per larger batch against the
pinned oracle before throughput runs. Compare the same production strict helper
at 256, 512 and 1024, with identical templates and settings. Record whole and
active rates, pair variation, cancellation and replacement p95/max, stale
results, temperature, power and VRAM. Capture device idle gaps only if available
without additional profiling privileges. Stop for sustained unowned utilization
above 35%, competing GPU/AI work, stale submission, safety errors or deadline.
Require idle average at most 20%. No administrator, public pool, system changes
or service interruption. Stage 4 counters remain independent and unmeasured.

PR #91 currently combines Stage 8 kernel research and host-side work. Review
the kernel experiments separately from the socket and batch commits. A split
would reduce review size, but the shared CUDA source and CMake changes require
careful dependency selection. Keep the existing draft and history intact until
the Owner chooses a split. Preserve PRs #87/#88 and their original evidence.

#### Production-adapter acceptance attempt, 2026-12-26

The 600-second Owner-approved window stopped at the first preflight sample
because the GPU client classifier reported `compute_or_unknown` alongside the
desktop. No worker or CUDA search was started. The single sample showed 8%
utilization and 30 °C. The 30-second average was not obtained. The original
sample did not retain the client identity, so the competing workload could not
be attributed. A later read showed only stale GPU contexts, which does not
establish what was present at the stop. The stop was preserved.

The local record is in `build/stage10-20261226/gpu-acceptance-600/summary.json`.
The supervisor snapshot matching its recorded SHA-256 is in the same directory.
The supervisor now records client identities when it stops. Its safety thresholds
and ownership checks remain unchanged. The production-profile entry point and
strict diagnostic helper compiled, and CPU contract tests passed. No new digest
parity, throughput, stability or cancellation GPU results are available.
Request a fresh Owner-approved window after competing work is resolved.

#### Stage 10.1 attribution and readiness, 2026-12-26

The stopped sample at 0.097 seconds retained only client kinds. The original
PID and workload cannot be reconstructed. A separate read-only Windows
snapshot captured ten samples over approximately 16 seconds. NVIDIA reported
20 C+G contexts, with per-process memory unavailable through NVML under WDDM.
Windows process and GPU counters identified 17 clients in the existing desktop
classification and three outside it: LockApp, LineCall and TabTip. Those three
were present across the snapshot, with no active engine utilization observed
for them in the sampled counters. Across Windows GPU adapters, the active
sampled engines belonged to Chrome (3D and video decode). NVIDIA device
utilization ranged from 6% to 9%.
These observations do not establish the original stopped PID or exclude
unsampled compute work. No Edison, Glimmer, ASR or TTS identity was established
from the observed client paths and process markers.

The local raw evidence is in
`build/stage10-1-20261226/host-snapshot.json` and
`build/stage10-1-20261226/native-attribution.json`. The matching binary and
source hashes are recorded in `build/stage10-1-20261226/artifact-identity.json`.
These files contain
machine-specific paths and are intentionally excluded from the repository.
The supervisor now retains raw NVIDIA query results, process identity and
creation time where accessible, query errors, observation timestamps and
client transitions. Failed queries and conflicting identities stop the run.
No allowlist entries or utilization thresholds were relaxed.

Windows native CPU CTest passed 24/24 and WSL/Linux passed 22/22, including
simulated appearance, disappearance, PID reuse, query failure, transient and
sustained utilization, unknown-client stop and owned-job deadline cleanup.
The native read-only attribution entry point also ran successfully. No CUDA
search, administrator operation, service interruption or public pool was used.

The previously recorded production, strict and diagnostic binary SHA-256
values still match the local files from the stopped attempt. The pinned oracle
also matches its recorded SHA-256. Reconfirm all artifact and source identities
before a new window. The current classifier would still stop on the three
unclassified clients. **NO-GO** remains in effect until they disappear or
their attribution and policy treatment are independently reviewed. The
16-second observation is not a 30-second idle preflight. A fresh Owner
approval is required for any future window of at most 600 seconds, with the
existing idle, competing-work, stale-submission and deadline stops. Stage 7
remains NO-GO and Stage 4 counters remain unmeasured.

#### Persistent-only follow-up

The [focused supervisor](../tools/research/gpu_stage9_acceptance.py) reuses the
recorded one-shot parity evidence and checks the repaired persistent path with
the [protocol probe](../tools/research/stage9_persistent_probe.py). CPU tests
exercise the probe over real subprocess pipes with a synthetic helper, including
cancel and shutdown. The supervisor compares
512 and 1024 independently against the same research helper at 256, with two
reversed 10-second pairs each, followed by 60-second runs and dense updates.
The total window is at most 450 seconds including the 30-second idle preflight.
Stop on errors, stale submission, competing GPU compute, sustained unowned
utilization above 35%, or the deadline. Fresh Owner approval is required.

#### Focused acceptance result, 2026-12-26

The [focused local evidence](VALIDATION_EVIDENCE/G4/stage9-focused-acceptance-20261226.json)
passed in 273.6 seconds of the approved 450-second window. The 30-second idle
average was 9.80%. The repaired persistent helper exhausted 2,048 nonces and
checked two full-digest hits per batch, including the uint32 boundary. The
earlier one-shot 10,000-digest evidence remains applicable to the unchanged
strict kernel.

Two reversed 10-second pairs per candidate measured median whole-session gains
of +75.44% for 512 and +252.85% for 1024 against the same research helper at
256. Active gains were +98.20% and +293.89%. One 60-second run per candidate
and 30 dense update rounds per variant completed without an observed submission.
Cancellation-observed p95 was 0.770 ms for 512 and 0.845 ms for 1024.
Replacement-start p95 was 51.60 ms and 53.16 ms respectively. These are local
loopback measurements. No direct device idle-gap measurement was available.

Keep 1024 as the leading research candidate. Before any production opt-in,
validate bounded cancellation and full-digest behavior through the production
adapter and obtain approval for any further GPU window. Production remains
capped at 256, poll remains the default, and Stage 7 remains NO-GO.

#### Stage 10.2 conditional client classification, audit only

The [read-only audit](../tools/research/gpu_client_audit.py) is separate from
the production acceptance supervisor. It requires Windows, Python, NVIDIA
SMI and PowerShell 7. It writes a new JSON file under `build` and never
starts a miner. The local capture at `build/stage10-2-20261226/readonly-audit-luid.json`
contains private machine paths and is not committed. The final capture had
16/16 valid samples spanning 30.69 seconds, with 5.94% mean NVIDIA utilization
and a 5–7% range. This was diagnostic sampling, not a GPU acceptance run.

The audit compares NVIDIA's CSV and detailed process lists, Windows process
identity and creation time, file signature and SHA-256, and sampled GPU Engine
counters. DXGI adapter enumeration maps the single NVIDIA device to its LUID;
the audit requires a counter for that LUID and treats activity on any adapter
as active. Missing counters, mismatched identities, changed processes, query
failures, incomplete coverage or excessive utilization hold the window.
The audit recognizes only the three specified installation paths and expected
signed publishers. No PID is permanently trusted.

| Client | Existing classification | Audit observation | Proposed action |
| --- | --- | --- | --- |
| LockApp | `compute_or_unknown` | Signed Microsoft path, no sampled engine activity, NVIDIA `C+G` | Hold unresolved compute context |
| TabTip | `compute_or_unknown` | Signed Microsoft path, no sampled engine activity, NVIDIA `C+G` | Hold unresolved compute context |
| LineCall | `compute_or_unknown` | Signed LY Corporation path, no sampled engine activity, NVIDIA `C+G` | Hold unresolved compute context |
| Other 17 clients | `desktop` | Outside the three-client signature policy, `C+G`; Chrome had sampled activity | Hold unverified client |

These are observations from one window. The three `known_idle_graphics`
labels mean the identified files had no sampled engine activity. They do not
prove continuous idleness or the absence of compute. The proposed policy
holds `C+G` even for these clients. A verified `G`-only LockApp or TabTip with
complete zero-activity coverage can be a candidate for Owner review. LineCall
also requires separate evidence about call and acceleration state and remains
held. No audit result
authorizes GPU execution. Active LineCall, including video or acceleration,
requires a new assessment and remains held.

The separate adversarial safety review identified limits that prevent promotion.
Signatures describe files on disk and do not attest running memory or loaded
modules. Sampled counters can miss short activity and cannot disambiguate
every compute context. Windows trust-store and path integrity matter. Existing
desktop classification relies on names and can accept active desktop clients;
the audit deliberately does not extend that policy to other clients. Review
must address all clients and unresolved `C+G` contexts before any policy
change. This is an engineering self-review with adversarial CPU tests, with
no independent third-party security review or certification.

Reference behavior is documented in Microsoft’s
[Authenticode cmdlet](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.security/get-authenticodesignature),
[DXGI adapter description](https://learn.microsoft.com/en-us/windows/win32/api/dxgi/ns-dxgi-dxgi_adapter_desc1)
and [GPU scheduling overview](https://devblogs.microsoft.com/directx/gpus-in-the-task-manager/).

Production adapter review found the Windows persistent default remains 256,
with explicit 512/1024 selection and no Linux larger-batch support. The
existing CPU contracts cover full 32-byte rechecks, request and generation
fencing, cancellation, replacement and child shutdown. Socket-event remains
loopback-only with poll fallback. A failed CUDA session is reset; this does not
establish automatic CPU fallback. The Stage 10 profiler targets the production
miner and strict helper, while full-digest parity uses a separate diagnostic
helper and pinned oracle. Physical production parity remains unverified.
The previously recorded binary and source hashes still match the local files
in the Stage 10.1 artifact manifest. Rehash before a new window.

Future GPU acceptance remains **NO-GO** until the Owner reviews a safe policy
for every context and separately approves the GPU window. The proposed maximum
is 600 seconds including 30 seconds of idle sampling, 120 seconds for parity
and startup, 120 seconds for reversed pairs, 180 seconds for stability,
90 seconds for dense updates and 60 seconds for cleanup and reserve. Stop
owned work by 580 seconds. Compare 256/512/1024 on the same production binary,
use 10,000 full diagnostic digests per larger batch against the pinned oracle,
and record whole/active H/s, cancellation and replacement latency, stale
results, temperature, power and VRAM. Stop for unknown or ambiguous contexts,
other GPU compute/AI work, stale submissions, safety errors, sustained usage
above 35%, an idle average above 20%, or deadline. No administrator, public
pool, system changes or Edison service interruption. Stage 7 remains NO-GO.

#### Stage 10.3 policy decision and acceptance readiness

**GPU acceptance remains NO-GO.** The existing Stage 10.2 capture contained
20 NVIDIA `C+G` clients, no `G`-only or `C`-only clients, and no query failures.
One client had sampled graphics/video activity and one had incomplete OS
identity. These observations overlap. No separate compute activity was proven
or ruled out. The proposed policy below is for Owner review only.

| Context | Observable evidence and residual risk | Proposed disposition |
| --- | --- | --- |
| NVIDIA `G` only | Stable path, creation time, verified signer and matching adapter counters can support a graphics identity. Sampling can miss activity. None observed in the capture. | Consider verified, continuously sampled idle LockApp or TabTip for separate Owner review only. Hold other clients. |
| NVIDIA `C+G` | All 20 observed. A signed file and zero sampled activity cannot exclude compute in the process. | Hold until compute attribution is resolved. Hold LineCall without independent call and acceleration state evidence. |
| Active compute | Compute context or attributable compute engine activity indicates competition. No separate active compute was established in the capture. | Stop immediately for non-owned compute. |
| Active graphics | One Chrome client showed sampled graphics/video activity. Activity can change between samples. | Hold non-owned active clients, including calls and accelerated video. |
| Unknown or conflicting identity | One OS identity was incomplete. A name or PID can be reused or spoofed. | Stop on incomplete, changed or conflicting identity. Retain history after disappearance. |
| Query failure | No failure in the capture. Missing NVIDIA or GPU Engine data prevents attribution. | Fail closed. Never substitute low utilization for missing evidence. |

Static review found a remaining supervisor gap. `gpu_client_attribution.py`
can classify a desktop basename despite incomplete identity, and
`gpu_stage9_acceptance.py` accepts classifications other than
`compute_or_unknown`, including `stale`. During owned GPU work, its global
utilization check is reset, so it cannot detect concurrent unrecognized work
through that check. The audit classifier is not the supervisor's admission
policy. Before a new window, require a separately approved and validated
deny-by-default policy in both preflight and runtime, including non-owned
clients while owned work is active. This finding is from source inspection.
No policy was enabled or GPU work started in Stage 10.3.

The production adapter review found no new consensus changes. Windows
persistent batch 256 remains the default, with explicit 512/1024 opt-in. Existing
CPU evidence covers full digest recheck, generation fencing, cancellation,
replacement and loopback lifecycle. Poll remains the default and fallback.
Linux retains its existing batch and wait behavior. The diagnostic parity
helper and production profile are distinct, so physical production parity
and throughput still require acceptance. Previously recorded Windows 25/25
and WSL 23/23 results were not rerun for this review.

For review, the reversible Host unit is the Windows loopback socket-event
wait with poll fallback and its CLI, build and lifecycle tests. Extract the
dependent wait headers and production hunks together if splitting the PR;
batch opt-ins are a separate unit. Stage 8 kernel outline changes are research
and should remain separately reviewable. The local Stage 9 socket-event
session gain was 24.77% with active throughput down 0.26%; Stage 8's lower
register count did not yield a gain. Research batch results do not establish
production gain. Preserve the existing history and PRs #87/#88.

The Stage 10.2 time budget remains the proposed acceptance plan. Fix and
validate the policy gap, pin the production binary and source hashes, and
obtain a fresh Owner approval before any GPU run. Stop owned work by 580 of
600 seconds. Record cancellation p95 and maximum, replacement latency,
stale submissions, temperature, power and VRAM. Stage 7 remains NO-GO.

#### Stage 10.4 supervisor safety correction, CPU only

The Stage 10 acceptance entry point now rejects incomplete or conflicting
process identity and detects PID reuse across observations. Desktop and monitor
names cannot authorize a reported compute client. During work, each reported
client must match both the identity read from a process handle and membership
in the owned Windows job. Global utilization is retained unchanged. It is
not attributed to other work when an owned client is present. A sustained
high global reading without a verified owned client still stops the run.

This does not prove that sampling detects every concurrent workload or that
NVIDIA exposes every context. No C+G exception was enabled. The audit-only
policy remains separate, and an incomplete or redacted identity can block even
owned work. GPU acceptance remains NO-GO pending a fresh Owner approval and
adequate attribution evidence. Stage 7 remains NO-GO.

The existing `gpu_client_attribution_contract` and
`gpu_client_policy_audit_contract` passed on native Windows and WSL Linux.
Fault injection covers identity failures and reuse, competing clients during
owned work, global utilization, cancellation, deadline and owned-job cleanup.
The native Windows test also checks job membership and identity using a local
CPU child. That Windows-specific test is skipped on Linux. No GPU search or
pool connection was started.

### Stage 11 offline acceptance and host overlap research

The single read-only preflight on 2027-01-01 at 03:41:53 UTC held before
CUDA search. The first sample reported 18 non-owned compute clients, 17 absent
or redacted identities and one incomplete or conflicting identity. The
separate GPU Engine query failed. The instantaneous 0% reading does not
establish a 30-second idle average. The local `build/stage11-20270101/preflight.json`
retains raw evidence and may contain private paths. No GPU work was launched.
Stage 7 and GPU acceptance remain NO-GO.

The [host overlap model](../tools/research/host_overlap_plan.py) is an isolated
CPU planning tool. It models one device request and up to one prepared host
successor. It does not change the production adapter. Preparation can overlap
the preceding device interval, but dispatch remains serial. Generation must
be checked before enqueue and before result submission. Replacement or cancel
discards superseded results and drains both slots before reuse or shutdown.
The model assumes non-preemptible preparation and device work, so cancellation
can wait for both to drain. It does not model real CUDA scheduling or IPC.

For eight hypothetical batches, a 26 ms device interval and 0.5 ms dispatch,
3 ms of preparation gives 24.5 ms of inter-batch gaps with one slot and
3.5 ms with two. With 40 ms preparation the gaps are 283.5 and 101.5 ms.
These are simulated gaps, not measured GPU idle or throughput. The historical
26 ms event envelope includes preparation and collection and cannot establish
the actual device interval or host preparation cost. Measure correlated
dispatch, preparation, transfers, device events and response first. The current
IPC allows one request in flight. Prefetching a known immutable slice would
require a separately owned buffer and a fence; it cannot predict a new job.
An asynchronous stream or pinned transfers would be a separate experiment
with explicit events and lifetime management. No speculative device enqueue
is proposed. Windows and WSL targeted model CTest passed.

#### Stage 11 follow-up — retained request residuals

The [CPU residual audit](../tools/research/stage11_host_residual_audit.py)
reconciled all ten retained profile hashes and source identities against the
[Stage 9 evidence](VALIDATION_EVIDENCE/G4/stage9-focused-acceptance-20261226.json).
For matrix-cache hits in the reversed short pairs, per-run median parent
child-wait minus CUDA event time was 0.593–0.682 ms at 256, 0.474–0.496 ms
at 512 and 0.362–0.363 ms at 1024. The corresponding worker-execution minus
child-wait medians were 4.637–5.413 ms, 9.565–9.842 ms and 4.152–4.156 ms.
No timing inversions appeared in these samples. Cold requests and stability
runs are reported separately by the tool.

These are differences of per-request durations, not measured idle gaps.
The CUDA event and host clocks differ, and worker execution encloses startup,
request handling, watcher join and candidate checking. Its residual cannot
be assigned to a single cause. Inspect the cancellation watcher's 2 ms sleep
and join alongside parent preparation and recheck with correlated intervals
before considering changes. A stop-aware wakeup is a candidate for an isolated
CPU lifecycle experiment. No production change or GPU gain is established.

#### Stage 11 watcher lifecycle experiment, 2027-01-02

The persistent adapter creates a `std::jthread` around `session_->search()`.
The watcher checks cancellation and deadline, then sleeps for 2 ms. On normal
return the parent sets `completed`, calls `request_stop()`, records child wait
and joins the watcher. The sleep cannot be interrupted by that stop request.
On an exception, the `jthread` destructor requests stop and joins. The join
therefore falls outside the recorded child-wait interval. Session completion
and the parent recheck still enforce generation fences.

The opt-in [CPU experiment](../tools/research/watcher_lifecycle.cpp) compares
the sleep loop with a stop-token-aware condition-variable wait using an
in-process framed mock. It covers completion, cancel, cancel transport failure,
replacement, shutdown, child error, concurrent cancellation and parent
exception unwinding. It uses one request at a time and rejects a superseded
generation before accepting a result. No socket, CUDA or miner is started.
Build with `-DPEPEPOW_WATCHER_LIFECYCLE_RESEARCH=ON` and run
`watcher_lifecycle_cpu_contract` through CTest. The executable accepts a round
count from 1 to 200, for example `watcher-lifecycle-research 60`.

Two runs per platform used 60 trials per scenario and mode, alternating order.
Normal completion join medians on Windows were 16.03–16.12 ms for sleep and
0.098–0.106 ms for stop-aware wait. WSL medians were 1.642–1.643 ms and
0.052–0.058 ms respectively. Cancellation and shutdown p95 showed no
consistent improvement. Replacement p95 fell from 48.27–48.39 to
31.96–32.29 ms on Windows and 6.735–6.738 to 4.736–4.751 ms on WSL. All
480 superseded responses were discarded. Parent exception unwinding and
cancel transport failure also passed the mock checks. Timing is sensitive to
host scheduling and the mock's timed waits.

The [CPU evidence](VALIDATION_EVIDENCE/G4/stage11-watcher-lifecycle-cpu-20270102.json)
contains per-run median, p95 and maximum timings, binary hashes and raw-output
hashes. This is a measured mock result, not production IPC latency or GPU
throughput. Stop-aware waiting wakes on the watcher's stop token; external
cancel still uses polling. The candidate merits a separate opt-in integration
experiment with the real CPU mock IPC adapter and stress tests. Production
code, defaults and consensus remain unchanged. GPU acceptance and Stage 7
remain NO-GO.

#### Stage 11 stop-aware IPC follow-up

The `PEPEPOW_RESEARCH_STOP_AWARE_WATCH` compile definition is enabled only
for the opt-in CPU test targets under `PEPEPOW_WATCHER_LIFECYCLE_RESEARCH`.
The default adapter retains its sleep loop. The candidate uses a stop-token
aware condition-variable wait and retains the 2 ms external cancellation
poll interval. Production defaults and consensus are unchanged.

The real persistent IPC session was exercised with the fake child on Windows
and WSL. Both variants passed lifecycle tests for cancellation, child error,
generation changes and recheck fencing. The candidate also passed the pinned
Core full-digest KAT and corruption checks. No CUDA helper ran.

Two reversed pairs per platform used three warmups and 60 measured requests
per process. Median mock request wall time was 15.851–15.892 ms with sleep
and 0.128–0.131 ms with stop-aware wait on Windows. WSL medians were
2.233–2.234 ms and 0.201–0.202 ms. The [IPC evidence](VALIDATION_EVIDENCE/G4/stop-aware-ipc-cpu-20270102.json)
records child wait, wall time, residuals, p95, maxima and artifact hashes.
The residual includes parent handling and join, so it is not a direct join
measurement. The fake child returns quickly and does not represent GPU work.
The result supports continued opt-in research. Production throughput and
long-running cancellation behavior still require separate acceptance.

#### Stage 11 paired adapter preparation

The optional `PEPEPOW_WATCHER_PAIR_RESEARCH=ON` build adds
`pepepow-watcher-control-miner` and `pepepow-watcher-candidate-miner`.
Both use the production adapter and loopback-only endpoint checks. The control
retains the sleep watcher and the candidate enables the stop-aware watcher.
Neither changes `pepepow-live-miner` or its defaults. The `--mine --help`
output identifies each variant.

Windows and WSL targeted CTest passed the paired CLI isolation and plan
contracts. The CLI test used a fake persistent IPC child and local Stratum
fixture to exercise replacement and stop-file shutdown. The plan contract
uses synthetic data to check pairing and reject mismatched identities.
No CUDA helper or GPU search ran.

The [proposed acceptance entry](../tools/research/gpu_stage11_watcher_acceptance.py)
requires fresh Owner approval and the existing fail-closed supervisor.
It compares two reversed 10-second pairs at 256 and 1024, runs a 60-second
stability profile per variant at 1024, and exercises dense replacement and
stop at both batches. The separate diagnostic parity phase checks 10,000 full
digests per larger batch against the pinned oracle. This checks the strict
helper, while the adapter retains its candidate recheck. The 600-second
budget includes the 30-second idle preflight and stops owned work at 580
seconds. Unknown clients, unsafe telemetry and stale submissions stop the
run. No production gain has been established. Stage 7 and GPU acceptance
remain NO-GO pending a new approved window and a passing preflight.

The single Owner-approved run on 2027-01-03 Taipei time stopped after
0.100 seconds. NVIDIA reported 18 clients. PID 1868 (dwm.exe) and PID 4
(System) lacked NVIDIA identity and process-query access. LockApp PID 10440
remained classified as compute_or_unknown. The supervisor stopped before
recording an idle sample or starting search. No 30-second average, parity,
throughput or cancellation result was established. The
[hold record](VALIDATION_EVIDENCE/G4/stage11-watcher-preflight-hold-20270103.json)
pins the local raw evidence and artifact hashes. Do not retry this window or
relax attribution. A future run requires fresh approval and a passing preflight.
