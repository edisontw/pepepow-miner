# Research verification ledger

Reviewed on 2026-11-04 (Taiwan time). This static research review predates real HooHash execution, pool connections, and performance measurements. The [G0 implementation notes](G0_IMPLEMENTATION_NOTES.md) document later source corrections and native synthetic C frontend testing. VERIFIED-SOURCE means static source confirmation. PROVISIONAL requires tests. BLOCKED precludes production use based on the available evidence. No item in this snapshot had passed runtime validation.

## Pinned snapshots

- Miner main: [780d49568989415818f984e1141c06d465dc0dcb](https://github.com/edisontw/pepepow-miner/tree/780d49568989415818f984e1141c06d465dc0dcb), eight Markdown files and no product code, CI, or LICENSE.
- Core master: [38e801428688dfd0aee272b4a91819ac1a13ab4e](https://github.com/MattF42/PePe-core/tree/38e801428688dfd0aee272b4a91819ac1a13ab4e).
- Pool main: [c1298d7b40e5e9fd39f76af179c6e10a1c313147](https://github.com/edisontw/pool-pepepow/tree/c1298d7b40e5e9fd39f76af179c6e10a1c313147).

The branch heads matched the historical planning SHAs. These audit snapshots did not introduce the dependencies or approve their distribution.

## Research decisions

| Source | Proposal or conflict | Decision |
| --- | --- | --- |
| [01: technical risks and recommendation](research/01_CORE_TECHNICAL_RESEARCH.md) | CPU/Stratum before GPU. Forking ccminer could accelerate NVIDIA work. | Build our own host with a license-reviewed reference adapter. Keep GPU forks outside the MVP baseline. |
| [02: conclusions, risks, and priorities](research/02_ARCHITECTURE_PERFORMANCE.md) | C++/Qt, CUDA first, HIP primary | Adopt the C++20 host. Qt is conditional first choice. CPU CLI first. Defer the AMD ADR until hardware is available. |
| [03: B3, D1, D2](research/03_PRODUCT_DEVELOPMENT_PLAN.md) | Rust/Tauri option and G0–G5/M0–M9 | Consolidate architecture decisions and track status using G0–G5 only. |
| 01 GPU sampling/full recheck versus 02 per-candidate verification | Share submission safeguards differ | Verify the full digest of every GPU candidate on CPU. |
| 01 4-byte nonce versus 02 64-bit allocator | Wire format and allocator width differ | Use uint32 on wire, allow uint64 internally, and prevent nonce wrap. |
| 02 new generation versus 01 previous-job grace | Work may be discarded early or submitted after invalidation | Track scheduler generation separately from job submission eligibility and verify using pool fixtures. |
| 02 24h/72h versus 03 24h | Release gates differ | Use a 24h functional gate and 72h stable-release gate. Disclose remaining Beta gaps. |
| 03 P0/P1 versus original README operating modes | Automatic load tuning, APIs, and services expand the MVP | Keep G2 to manual profiles and event diagnostics. Defer automatic activity detection and remote administration. |

## Source evidence and engineering actions

Links pin SHAs and identify symbols. Rerun affected acceptance tests when sources or toolchains change.

| ID / status | Source and observation | Action or gate |
| --- | --- | --- |
| R01 VERIFIED-SOURCE | [Core spec](https://github.com/MattF42/PePe-core/blob/38e801428688dfd0aee272b4a91819ac1a13ab4e/doc/hoohash_spec.md): 80-byte header, LE nonce at offsets 76–79, seed masking | Build byte-level G0 fixtures using the Core preimage. |
| R02 VERIFIED-SOURCE | [block.cpp GetPOWHash](https://github.com/MattF42/PePe-core/blob/38e801428688dfd0aee272b4a91819ac1a13ab4e/src/primitives/block.cpp): 0x4000 HooHash has priority over 0x8000; digest is copied with memcpy after serialization | Pin version and header independently of reported fork heights. Verify chainparams activation separately. |
| R03 VERIFIED-SOURCE | [hoohash.c](https://github.com/MattF42/PePe-core/blob/38e801428688dfd0aee272b4a91819ac1a13ab4e/src/crypto/hoohash/hoohash.c): hoohashv110 reverses at the end, selects HAVE_OPENLIBM conditionally, and fills invalid-length output with 0xff | Avoid a second reversal in the adapter. Record actual OpenLibm compiler configuration. The block.cpp invalid-length path fills zeros. Reject invalid input in the harness before interpreting any digest. |
| R04 VERIFIED-SOURCE / runtime pending | [dev_vectors.cpp](https://github.com/MattF42/PePe-core/blob/38e801428688dfd0aee272b4a91819ac1a13ab4e/src/crypto/hoohash/dev_vectors.cpp): fixed seed generates 100 headers and calls the same hash function | Suitable as a corpus generator starting point. Independent expected values and chain provenance require separate evidence. Verify byte-swap comments against block.cpp. |
| R05 VERIFIED-SOURCE | [verify_known_vector.c](https://github.com/edisontw/pool-pepepow/blob/c1298d7b40e5e9fd39f76af179c6e10a1c313147/apps/pool-core/tools/verify_known_vector.c): full header and digest literals, eight-byte memcmp, return 0 on FAIL | Issue #1 tracks the candidate's Core origin and encoding. Require full KAT evidence and nonzero exit when the final byte is mutated. |
| R06 VERIFIED-SOURCE | [stratum_protocol.py](https://github.com/edisontw/pool-pepepow/blob/c1298d7b40e5e9fd39f76af179c6e10a1c313147/apps/pool-core/stratum_protocol.py): format_prevhash_for_stratum reverses each 4-byte word. Inspect notify/subscribe structure and both object and submit-array errors. | Pin complete notify-to-header80 fixtures and test both error shapes. |
| R07 VERIFIED-SOURCE / boundary pending | [stratum_ingress.py](https://github.com/edisontw/pool-pepepow/blob/c1298d7b40e5e9fd39f76af179c6e10a1c313147/apps/pool-core/stratum_ingress.py): STRATUM_DIFF1_TARGET_PEPEPOW_POOL = 0000ffff…; _share_target_from_difficulty computes int(D1 / difficulty) with a float input and clamps to [1, 2^256−1] | The floor formula in 01 summarizes the math. Compare exact integer/rational targets with pool rounding, test target−1/target/target+1 and tiny or nonfinite difficulty, and hold interoperability acceptance for unexplained differences. |
| R08 VERIFIED-SOURCE | In the same file, _manual_share_difficulty_from_password divides the sd= path by 65536 at a different layer from the miner-facing target baseline | Verify configuration-to-wire-to-target behavior with fixtures before applying scale to set_difficulty messages. |
| R09 Upstream relicensing verified / distribution review pending | The Core hoohash.c MIT header names Hoosat `9634f11410a2d71be21086e813263fa007fb6810`. Reports 01 and 02 differed in their description of upstream repository and file licensing. | Follow-up confirmed 9634f114 was the original author's GPLv3-to-MIT commit and classified the BLAKE3 differences. See the G0 implementation notes. Retain old header discrepancies and notices. OpenLibm file-by-file and final distribution review remain pending. |
| R10 PROVISIONAL | Report 02 claims on FP64, throughput, AMD Windows capability, and competitor performance. Report 03 claims on GUI/telemetry feasibility. | No repository hardware/build evidence at this snapshot. Verify each OS, device, and driver. Benchmark claims require local evidence. |
| R11 PROVISIONAL | Reports 01 and 02 on SafeComplexTransform, constants, NaN/Inf, and floating-point order | Compare each relevant symbol and intermediate value against pinned Core. The whole algorithm audit was pending. Consensus changes require independent evidence. |

## Evidence requirements

Record results under `docs/VALIDATION_EVIDENCE/<gate>/<run-id>/`: source manifest, fixtures, actual commands, stdout and stderr, exit codes, OS, CPU, compiler and flags, passed/failed/pending status, and limitations. The path did not yet exist at this snapshot.

Promote external claims only with a permalink and test evidence. The implementation PR for each gate owns that evidence.

## Phase II Research 04–07 integration review

Reviewed on 2026-11-30 against miner main `dd3a88c65c0e48b06878bf22a426fa4f6ea1fc49`. Upload commit cdf6e05eb1d87426505ed0a782cf61fb3de695dc added reports 04–07. Reports 04–06 identify miner main `3f0b6b1a3f141328694b0fad19ce9cfcb921130d` and PR #61 HEAD `5ec451290fb8f48c896108a39a879acc47201d74` as historical examined revisions. PR #61 later merged as `395f3989c641ac26f34ef8088e78c5e3be38b6a2`, PR #62 as `2dad37c962d73dce45920418248b6f6362a837b4`, and PR #63 as current main `dd3a88c65c0e48b06878bf22a426fa4f6ea1fc49`. PRs #62 and #63 do not change the CUDA/Stratum source audited by reports 04–06.

Report 07 identifies itself as a reconstruction because its original attachment was inaccessible. Its statement that reports 04–06 were not retrieved at authoring time is retained as historical provenance; this review compared its recommendations against reports 04–06 and current repository contracts. It is not represented as a byte-identical recovery.

### Source and citation provenance

- Report 04 CUDA references resolve to the examined PR #61 revision and match current-main blobs: [process](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp) e070e36c52d6ef627f3fe97c987ce24decb764f0; [helper](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu) 603a037d10730cc3521e52489025a38bb02cd769; [decoder](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_result_decoder.hpp) 1655849967d2e2584f363505494225952af719ad. [CUDA/Stratum doc](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/docs/CUDA_STRATUM_INTEGRATION.md) matches blob c883577cbfcee0535fe9963b551c0b2c896bfdab. These are source-identity checks, not new runtime validation.
- Report 04 markers were mapped to existing references where traceable. The Owner-supplied Phase II brief is absent; that source gap remains explicit. Report 05 had no clickable URLs in its References section, so its source identifiers were removed instead of guessed. Report 06 generated markers point to its in-document source sets. No sandbox attachment link remains in reports 04–06.
- Report 06 Pool files were later matched to Pool main 7c5307f362c99156ad2732ad7224426a7c7eb25e. The guide, protocol, ingress and template-job files match blobs de2629a100f8eee8c1f26fbe2b6e3c4b50383ee6, 313cd7d393c2de2d58403adc45895aa6dd7d1b10, ec794bf28bbb70ad726b118a7d80c0afc3cfafe6 and 4a77728dd2f9f80da8fd08abdfafe42747751c49. This pin supports fixture provenance, not production acceptance.
- Report 07 keeps its reconstruction/source limitations, including secondary URLs not freshly opened in that research.

### Cross-document comparison

Compared reports with [ADR-0001](adr/0001-persistent-cuda-engine.md), current/proposed distinctions in [EVENT_SCHEMA.md](EVENT_SCHEMA.md), overlapping timer semantics in [BENCHMARK_PROTOCOL.md](BENCHMARK_PROTOCOL.md), and the evidence map in [ACCEPTANCE_MATRIX.md](ACCEPTANCE_MATRIX.md). ADR-0001 remains **Proposed**. [ROADMAP.md](ROADMAP.md) remains the formal gate authority; no research or mock result changes G0–G5 or Distribution License Compliance.

### Research-to-implementation decision matrix

| Research finding | Current implementation | Source / evidence | Disposition | Related ADR | Required tests | Priority |
| --- | --- | --- | --- | --- | --- | --- |
| Persistent CUDA should reuse process/context across requests; distinguish this from reuse within one invocation. | One-shot helper allocates buffers and builds/reuses its matrix across batches in one invocation, then exits. No production persistent C++/CUDA engine exists; PR #63 is a Python reference only. | [CUDA helper](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu); [PR #63](https://github.com/edisontw/pepepow-miner/pull/63) | VALIDATE | ADR-0001 (Proposed) | C++ interface/fake child; bounded framing/lifecycle; measure context/matrix reuse; paired GPU benchmark before mode selection. | P1, after P0 and submit fixture |
| Separate context initialization, allocation/free, preparation, transfer, kernel, CPU check, child wall/wait and IPC; intervals may overlap. | Parent child-start/wait/cleanup and helper timers exist. Child wait encloses nested helper work; context initialization and allocation/free are not separately timed. | [PR #61 timing source](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp); [Benchmark Protocol](BENCHMARK_PROTOCOL.md) | ADOPT | ADR-0001 (Proposed); BENCHMARK_PROTOCOL | Assert timer boundaries/overlap; compare against wall clock; never sum nested intervals as exclusive time. | P1 |
| Preserve helper-side and parent-side complete CPU digest checks during migration. | CUDA helper verifies through the pinned CPU oracle; parent independently recomputes full digest/header before accepting a candidate. | [CUDA helper](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu); [parent process](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp); historical Owner evidence: 22/22 CUDA candidate rechecks | ADOPT | ADR-0001 (Proposed) | Keep both boundaries initially; test verifier failure, corrupted candidate, stale generation and complete 32-byte digest mismatch. | P0 invariant |
| Use paired cold/warm measurements before performance changes. Do not rewrite FP64 or compiler behavior based on speculation. | One-shot remains the baseline; no paired persistent CUDA evidence exists. Research 05 provides hypotheses, not a production benchmark. | [Research 05](research/05_HOOHASH_V110_PERFORMANCE_ENGINEERING.md); [Benchmark Protocol](BENCHMARK_PROTOCOL.md); [G4 roadmap](ROADMAP.md) | VALIDATE | ADR-0001 (Proposed) | Same host/build/driver/workload pairs; stage intervals and complete parity for any proposed change. | P2, after instrumentation |
| Defer FP64 kernel, fast-math, FMA/reassociation or OpenLibm changes until measurement and full parity justify them. | No altered compiler/math behavior is adopted here; one-shot remains the correctness baseline. | [Research 05](research/05_HOOHASH_V110_PERFORMANCE_ENGINEERING.md); [G0 source audit](G0_SOURCE_AUDIT.md) | DEFER | ADR-0001 (Proposed; consensus changes need separate review) | Paired stage profiles; intermediate and complete 32-byte CPU/Core parity including negative controls. | P2 |
| Pin exact Pool source SHA and target-conversion vectors; do not assume Bitcoin difficulty × 2^32. | Report-referenced Pool sources are pinned at 7c5307f; miner target conversion needs independent boundary fixtures. | [Pool protocol](https://github.com/edisontw/pool-pepepow/blob/7c5307f362c99156ad2732ad7224426a7c7eb25e/apps/pool-core/stratum_protocol.py); [Research 06](research/06_STRATUM_SCHEDULING_AND_SHARE_QUALITY.md); [G1 roadmap](ROADMAP.md) | VALIDATE | None; G1 authority stays in ROADMAP | Pin source in fixtures; test target−1/target/target+1, byte order, difficulty update and accepted/rejected vectors. | P1 before fixture expansion |
| Keep immutable job/target snapshots, generation fencing, duplicate prevention, unknown submit outcomes and same-mode failover. | PR #61 records session/job generations and distinct stale, submitted, rejected, unanswered and duplicate-prevention events; EVENT_SCHEMA distinguishes current events from proposals. | [EVENT_SCHEMA](EVENT_SCHEMA.md); [PR #61](https://github.com/edisontw/pepepow-miner/pull/61); [Research 06](research/06_STRATUM_SCHEDULING_AND_SHARE_QUALITY.md) | ADOPT | ADR-0001 (Proposed for persistent snapshots); EVENT_SCHEMA | Separate schedule wait from response wait; test delayed/unanswered response, disconnect/reconnect, old-generation candidate and duplicate prevention; preserve POOL/SOLO mode. | P1 |
| Prioritize Windows creation-time Job Object containment and fail-closed cleanup. | A separate GUI lifecycle candidate exists outside main and remains unaccepted and untested; PR #63 does not address GUI containment. | [Research 07](research/07_CROSS_PLATFORM_LIFECYCLE_SECURITY_DISTRIBUTION.md); [GUI lifecycle boundary](GUI_ALPHA_DECISION.md) | VALIDATE | None; GUI lifecycle safety contract | Fake CLI/grandchild forced-GUI-exit and early CLI exit; cooperative Stop/Exit/start race; nested jobs; handle non-inheritance; fail-closed setup; generation-fenced callbacks; owned-process-only cleanup. | P0 |
| Stage Linux containment separately from Windows containment. | Main has explicit Linux process-group cleanup; native Linux crash containment, GUI and CUDA acceptance are not established. | [Research 04](research/04_PERSISTENT_CUDA_ENGINE.md); [Research 07](research/07_CROSS_PLATFORM_LIFECYCLE_SECURITY_DISTRIBUTION.md) | DEFER | Separate Linux platform decision required | Native child/grandchild crash, parent-death, cancellation and cleanup tests; later native GUI/CLI acceptance. | P2, staged |
| Keep clean-machine packaging, SBOM and license compliance as a separate distribution stage. | Private bundle evidence does not clear an exact public package; Distribution License Compliance remains pending. | [Research 07](research/07_CROSS_PLATFORM_LIFECYCLE_SECURITY_DISTRIBUTION.md); [THIRD_PARTY_NOTICES](../THIRD_PARTY_NOTICES.md) | DEFER | No ADR; release gate is authoritative | Clean-host relocation/restricted-PATH smoke; exact package dependency closure, SBOM, notices and license review before distribution. | P2, after product validation |
| Reject claims that persistent mode is faster, historical rejections were stale, or mock/source review establishes GPU/gate acceptance. | Evidence remains separate: Windows CPU 992/8; Desktop Alpha 37/0 with 22/22 CUDA rechecks; continuous RTX 3060 POOL 258/6 with unknown rejection causes; PR #63 mock tests. The 24-hour soak remains pending its scheduled verifier. | [Development status](DEVELOPMENT_STATUS.md); [Acceptance matrix](ACCEPTANCE_MATRIX.md); [PR #63 CI](https://github.com/edisontw/pepepow-miner/actions/runs/46425084146) | REJECT | ROADMAP is authoritative | Require paired hardware evidence for speed claims; preserve unknown outcomes and separate mock, loopback, live-pool and physical evidence. | All priorities |

### Validation boundary and next work

PR #63 exact head 2bd2d1454dd7f22baf22dc633e366cfe04cfd4e5 passed 20/20 focused Python tests on Windows 11/Python 3.13.17. Exact-head Actions run [46425084146](https://github.com/edisontw/pepepow-miner/actions/runs/46425084146) passed on Windows Server 2022 and Ubuntu 24.04, and Codex review reported no major issues. This verifies the Python protocol reference only; no C++ transport, CUDA engine or physical-GPU comparison was run. These checks were not rerun for this documentation update.

The WSL 24-hour localhost CPU soak remains independent and pending its one-shot verifier; it was not polled or restarted for this review. After CPU isolation is no longer needed, run the focused Windows GUI process-tree tests, then the deterministic submit-latency fixture. Start the C++ transport/interface prototype after P0 lifecycle and mock IPC contracts pass applicable review and focused tests.

## R08 stacked draft provenance review

The local refs for [#87](https://github.com/edisontw/pepepow-miner/pull/87) and
[#88](https://github.com/edisontw/pepepow-miner/pull/88) resolve to
`604531882d615cd3a7bc260bc6e9fa9a269501a1` and
`d41db20a67ddb5861c33f5a07fbb4ccc67cf6d66`. The former is an ancestor of the
latter. Both diverge from current main. Preserve both refs and their original
evidence. Do not merge the stack or delete its branches as a cleanup shortcut.

The following is a proposed selective transfer, with no data copied in this
review. Paths below are relative to the #88 tree under
[`docs/research/evidence/r08`](https://github.com/edisontw/pepepow-miner/tree/d41db20a67ddb5861c33f5a07fbb4ccc67cf6d66/docs/research/evidence/r08).

| Category | Provenance and proposed handling |
| --- | --- |
| Original CPU packages | `original-packages/round1` and `round2` retain supplied source, CSVs, logs and checksum lists. Keep originals in #87 with `IMPORT_AND_LICENSE_NOTES.md`. Transfer only a source pointer, package checksums and selected failure fixtures when needed. Review redistribution before copying source. |
| Independent oracle | `independent-oracle-parity-2026-12-10.md`, `p0/pinned-oracle-parity.json` and `p0/build-link-evidence.txt` identify Core `bc08108ceccd957c79040dc7fedc1d56d8d47f97` and OpenLibm `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`. Preserve the independent build/link identity and per-header transcript hashes. Compare with the existing pinned oracle before adopting any small KAT; a system-libm mirror is not an independent oracle. |
| Frozen million-case corpus | `million-nonce-precision-2026-12-11` contains the template CSV, manifest, summaries, mismatch and edge-case records. Preserve schedule SHA-256 `6845c2952ffb5f666814ecc2f8bf380a2785b2a4be418a60bdf4c5c8399ce821`; reuse the generator and manifest only if a later experiment needs this corpus. Keep large transcripts at the source ref. |
| GPU study | The #88 delta adds `cuda-sm86-mixed-precision-2026-12-11`, two R08 tools and a benchmark test, and changes shared CUDA/CMake files. Review only isolated research changes against current strict/LUT code. Preserve Q22/Q24 failures as historical evidence and keep both paused. Q28 remains research-only. Do not cherry-pick shared CUDA changes wholesale. |
| Artifact identity | Retain per-run executable, source, compiler, oracle and corpus hashes alongside each result. The #88 README's local audit maps the retained FP64 million report to executable `3a3779a1beeefb45339a4f0d01783a0169bfbaafe68605cad90d7eeae984265f` and oracle `c0ca96c381a6224bf067e3617df75c3b4fca7477465901566e4a99c826fb556c`. The listed `4d50675e0f9c1cb65f7353e7ec080153593175f607da7cb7ce27b2aab7a2e61c` remains unreconciled. Later summary-time hashes do not prove the bytes used by every repetition. Keep these identities separate and require pre/post-run hashes for new measurements. |

The local Git tree comparison found 78 #87 R08 evidence paths and three R08
tools, with no identical Git blobs anywhere in the current tree. The #88
evidence/tool delta adds five paths. This is a byte-identity check only.
Before transferring anything, compare source pins, corpus schedule, purpose
and existing results for semantic overlap. Record source commit, path, blob
and SHA-256 for each selected artifact, link the original, and preserve
exceptions and unresolved identities. No historical research was rerun.

## Stage 9 host wait and batch disposition

| Candidate | Evidence and disposition |
| --- | --- |
| Windows socket event | The [batch 256 research](VALIDATION_EVIDENCE/G4/socket-event-stability-gpu-20261225.md) reports +24.77% whole-session and −0.26% active throughput. The [CPU integration checks](VALIDATION_EVIDENCE/G4/socket-event-optin-cpu-20261225.md) support a loopback-only opt-in. The [partial native acceptance](VALIDATION_EVIDENCE/G4/stage9-batch-acceptance-20261226.json) measured +14.28% whole-session and +0.23% active in two short reversed pairs. Poll remains the default. Longer production stability remains unverified. |
| Larger physical batches | The [CPU model](../tools/research/host_batch_plan.py) checks logical partitioning and generation gates. After correcting the decoder limit, the [focused local acceptance](VALIDATION_EVIDENCE/G4/stage9-focused-acceptance-20261226.json) passed persistent probes, paired profiles, 60-second stability and dense updates. Whole-session median gains were +75.44% for 512 and +252.85% for 1024 versus research 256. Cancellation and replacement latency remain bounded in the observed runs. Keep 1024 research-only pending production-adapter validation. |
| Double buffering and streams | Deferred until correlated host and device timing identifies a bottleneck. Require bounded in-flight work, independent buffer ownership, cancellation and generation checks, and teardown tests. |
| Stage 8 outline | [The recorded comparison](VALIDATION_EVIDENCE/G4/gpu-stage8-20261225.md) shows 63 versus 80 registers and −1.18% whole-session throughput. LUT won both isolated digest pairs. No promotion. |
| FP64 and Q28 | Research-only interval argument remains conditional on its stated arithmetic assumptions. Q22/Q24 remain paused. Stage 7 remains NO-GO. |

### Stage 10 disposition

| Candidate | Evidence and disposition |
| --- | --- |
| Windows persistent 512/1024 | CPU-only adapter and protocol checks cover explicit opt-in, full-digest recheck, nonce limits, cancellation and generation fences. Default remains 256. Production GPU parity and throughput require a separately approved window. |
| Batch attribution | The retained Stage 9 events include preparation and collection. Larger physical grids reduce repeated launches per logical window. Pure FP64 and host contributions remain unmeasured. See the Stage 10 audit in [WORK_SEQUENCE.md](WORK_SEQUENCE.md). |
| Further host changes | Evaluate persistent-worker handoff, double buffering, streams and adaptive sizing independently after measuring production idle gaps. Preserve bounded cancellation and generation ownership. |

### Stage 11 host overlap disposition

| Candidate | Evidence and disposition |
| --- | --- |
| Bounded host preparation | The [CPU model](../tools/research/host_overlap_plan.py) permits one device request and one prepared successor. It quantifies hypothetical overlap and cancellation drain, with no device measurements. Test correlated preparation and dispatch costs before implementation. |
| Async streams and double device buffers | Deferred. The Stage 9 event envelope cannot isolate idle time. Separate pinned-memory ownership, stream events, generation fences and teardown would require independent validation. |
| R08 provenance | The preserved [#87/#88 review](#r08-stacked-draft-provenance-review) remains the source for selective evidence transfer. No historical data or mixed-precision code was imported. Q28 remains research-only and Q22/Q24 remain paused. |
| Parent request residuals | The [offline audit](../tools/research/stage11_host_residual_audit.py) checks ten retained profile hashes and separates cache hits from misses. Worker time outside child wait is measurable, but its cause and device idle gaps remain unresolved. See [WORK_SEQUENCE](WORK_SEQUENCE.md) for ranges. |
| Stop-aware watcher | The [CPU mock experiment](VALIDATION_EVIDENCE/G4/stage11-watcher-lifecycle-cpu-20270102.json) reproduced lower normal join latency on Windows and WSL. Cancel and shutdown showed no consistent p95 gain. Replacement and exception paths passed the bounded mock checks. Consider a separate opt-in CPU IPC integration test. Production and GPU gains remain unverified. |
| Stop-aware IPC candidate | The [CPU IPC evidence](VALIDATION_EVIDENCE/G4/stop-aware-ipc-cpu-20270102.json) records two reversed pairs per platform. The opt-in candidate passed real session lifecycle and pinned Core KAT tests using a fake child. Normal mock request wall time improved. External cancellation still polls, and GPU throughput remains unmeasured. Keep the default unchanged. |
| Paired adapter preparation | Two optional loopback-only miners now expose the sleep control and stop-aware candidate through the same production adapter. Windows and WSL targeted CPU tests passed using a fake IPC child and synthetic plan results. The [bounded acceptance plan](../tools/research/gpu_stage11_watcher_acceptance.py) still requires fresh Owner approval and a passing preflight. GPU gain and long-running cancellation remain unverified. |
| Paired GPU acceptance hold | The [single approved attempt](VALIDATION_EVIDENCE/G4/stage11-watcher-preflight-hold-20270103.json) stopped on incomplete GPU client identity before search. No idle average or performance result was obtained. Keep the candidate research-only and Stage 7 NO-GO. |
