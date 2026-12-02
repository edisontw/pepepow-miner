# PEPEPOW Miner documentation index

**Status snapshot: 2026-12-02 (Asia/Taipei), current `main` `60fa41c043599162d336b300516865e5494bb085`.** PR #78 integrated one-shot CUDA lifecycle instrumentation; exact-head checks passed 9/9 and Codex Review found no issues. PRs #79–#81 integrated the opt-in persistent CUDA child and RTX 3060 native validation evidence. PR #82 merged the Desktop Alpha manual one-shot/persistent engine selector, bilingual cache diagnostics, and lifecycle profiler from reviewed head `05425df2f669349f4f30600392760648a5721a79`; its 11 exact-head checks passed and Codex Review found no major issues. PRs #83–#84 added Owner bundle input preflight and status evidence. The local [Windows input preflight report](VALIDATION_EVIDENCE/G3/windows-v014-owner-input-preflight-2026-12-02.md) and [review-only bundle candidate report](VALIDATION_EVIDENCE/G3/windows-v014-owner-bundle-candidate-2026-12-02.md) document the staged inputs and package checks; the candidate is not cleared for transfer or release. A focused [resource-safety follow-up](VALIDATION_EVIDENCE/G4/persistent-cuda-resource-safety-2026-12-02.md) passed 11/11 allocation/event failure injections, two persistent helper contract runs, and 4/4 parent/session lifecycle tests; these do not pass formal gates. One-shot remains the default and persistent mode remains opt-in; formal G0–G5 acceptance is unchanged. The 10-minute RTX 3060 stability evidence does not satisfy 24-hour observation. Distribution License Compliance remains pending. The historical WSL 24-hour localhost CPU soak remains INCOMPLETE. The project remains pre-release and is not a supported miner.

**Follow-up:** Desktop Alpha v0.1.2 telemetry and diagnostics were integrated in main [6b0d0c9](https://github.com/edisontw/pepepow-miner/commit/6b0d0c9572e44e0e232f50f2eaca3ae5a243b45c). The separate continuous RTX 3060 POOL run reported 258 accepted and 6 rejected responses; this does not change the gate status above.

**v0.1.3 profiles:** The [Windows localhost profiling record](VALIDATION_EVIDENCE/G4/desktop-alpha-v013-loopback-profiling-windows-2026-11-30.md) separates CPU/CUDA active and whole-session rates and reports CUDA child, kernel, transfer, and job-preparation timings. The [WSL Ubuntu 24.04 build and 120-second CPU loopback record](VALIDATION_EVIDENCE/G4/desktop-alpha-v013-linux-wsl-2026-11-30.md) adds Linux Release coverage. Neither diagnostic profile is an apples-to-apples comparison with the historical continuous POOL run or bare-metal Linux acceptance.

**v0.1.4 persistent CUDA:** The [native RTX 3060 validation report](VALIDATION_EVIDENCE/G4/persistent-cuda-native-final-2026-12-02.md) records KAT, 10,005 full digests, focused CUDA tests, cleanup results, and localhost loopbacks. The [paired profiles](VALIDATION_EVIDENCE/G4/persistent-cuda-main-paired-2026-12-02.md) report bounded same-host measurements and their limits. They are not a performance acceptance or G4 pass.

**v0.1.4 private bundle stage:** A local review-only Windows candidate now has runtime dependency closure, source/build provenance, an SPDX inventory, a checksum manifest, and restricted-PATH/relocation smoke results. Package-specific license review remains open; see the [bundle candidate evidence](VALIDATION_EVIDENCE/G3/windows-v014-owner-bundle-candidate-2026-12-02.md). The candidate has not been transferred or released.

**Persistent CUDA deadline follow-up:** The [parent-managed deadline validation](VALIDATION_EVIDENCE/G4/persistent-cuda-parent-deadline-followup-2026-12-02.md) records the fix for long persistent requests and its focused RTX 3060 checks. PR #79 is integrated; one-shot remains the default.

## Canonical reading order

### Engineering sequence

Read these implementation references in order after the project README and before changing code:

1. [Agent workflow](../AGENTS.md)
2. [Roadmap](ROADMAP.md) — canonical formal gate and release status.
3. [Work sequence](WORK_SEQUENCE.md) — dependency-aware engineering queue.
4. [Acceptance matrix](ACCEPTANCE_MATRIX.md) — evidence map and planned validation; it does not change roadmap status.
5. [Benchmark protocol](BENCHMARK_PROTOCOL.md) and [event schema](EVENT_SCHEMA.md) when changing profiling or diagnostics.
6. [ADR index](adr/README.md) and the applicable decision record before architecture work.

| Document | Purpose |
| --- | --- |
| [Project README](../README.md) | Product scope and release safety boundary |
| [Development handoff](DEVELOPMENT_STATUS.md) | Current implementation, evidence, and acceptance blockers |
| [Roadmap](ROADMAP.md) | G0–G5 acceptance criteria and phase status |
| [G0 validation plan](G0_TECHNICAL_VALIDATION.md) | G0 Technical Validation acceptance and its separate distribution boundary |
| [Source audit](G0_SOURCE_AUDIT.md) | Pinned sources, candidate provenance, and license review |
| [Implementation notes](G0_IMPLEMENTATION_NOTES.md) | Historical G0 harness and test records |
| [Research library](research/README.md) | Reports 01–03 with separate English translations; Phase II reports 04–07 in English |
| [Research ledger](RESEARCH_LEDGER.md) | Source review and unresolved assumptions |
| [Architecture decisions](ARCHITECTURE.md) | CPU/Stratum/GUI/GPU architecture |
| [Desktop Alpha decision](GUI_ALPHA_DECISION.md) | Qt mock prototype selection, process boundary, licensing limits, and pending G2 acceptance |
| [v0.1.4 preparation index](v0.1.4/README.md) | Proposed persistent CUDA engine ADR, deterministic submit-latency fixture design, and v0.1.3 Owner checklist |
| [Source manifest](sources/g0-source-manifest.json) | Source revision and blob inventory |
| [OpenLibm Windows compile inventory](sources/openlibm-windows-compile-inventory.json) | Full pinned Windows portable-C translation-unit and header-signal records |
| [Provenance and license assessment](sources/G0_PROVENANCE_LICENSE_ASSESSMENT.md) | Technical source evidence separated from unresolved redistribution review |
| [Windows 11 owner acceptance](G0_WINDOWS11_OWNER_ACCEPTANCE.md) | Native Debug/Release full-parity procedure for the Owner host |
| [Windows 10/11 physical acceptance runbook](WINDOWS10_11_PHYSICAL_ACCEPTANCE.md) | Codex Local PowerShell runner for exact-main native G0/G1 technical evidence |
| [Windows 11 native G0/G1 evidence](VALIDATION_EVIDENCE/G0/windows11-native-g0-g1-2026-11-24.md) | Native Windows 11 Debug/Release parity and offline G1 test record |
| [G1 transport, reconnect, and worker evidence](VALIDATION_EVIDENCE/G1/transport-reconnect-cpu-workers-2026-11-25.md) | Exact-head Linux/Windows Server CI and local regression record for PRs #22, #24, and #25 |
| [HooHash worker audit](VALIDATION_EVIDENCE/G1/hoohash-v110-worker-audit-2026-11-25.md) | Pinned-source concurrency inspection, targeted digest parity, TSan scope, and local benchmark |
| [Distribution License Compliance](../THIRD_PARTY_NOTICES.md) | Exact-package notices, provenance, SBOM, and pre-release status |
| [Linux Debug dependency inventory](sources/linux-debug-build-dependency-inventory.json) | Actual Debug compile inputs, included headers, linked archive members, and dynamic dependencies |
| [Linux Release dependency inventory](sources/linux-reference-build-dependency-inventory.json) | Actual Release compile inputs, included headers, linked archive members, and dynamic dependencies |
| [Windows 11 CPU benchmark evidence](VALIDATION_EVIDENCE/G1/cpu-benchmark-windows11-2026-11-25.md) | Reproducible offline hashrate, resource measurements, worker parity, and current integration limits |
| [Windows 11 UCRT64 benchmark and stability report](VALIDATION_EVIDENCE/G1/cpu-benchmark-windows11-ucrt64-gcc-2026-11-25.md) | 60-second thread matrix, 30-minute bounded stability run, 256-worker smoke test, stale-job switching, profiling evidence, and local regression results |
| [Windows 11 CPU/POOL evidence](VALIDATION_EVIDENCE/G1/windows11-cpu-pool-acceptance-2026-11-27.md) | Historical bounded live CPU run: 1,000 answered replies, 992 accepted, 8 generic rejects; G1 remains unaccepted |
| [Desktop Alpha real-POOL/SOLO Owner evidence](VALIDATION_EVIDENCE/G1/desktop-alpha-real-pool-owner-2026-11-29.md) | POOL aggregate plus four-config CPU/CUDA POOL/SOLO reconciliation; G1/G2/G4 remain unaccepted |
| [Desktop Alpha v0.1.1 continuous RTX 3060 POOL evidence](VALIDATION_EVIDENCE/G1/desktop-alpha-v011-rtx3060-continuous-pool-owner-2026-11-29.md) | Separate Owner-reported continuous CUDA POOL aggregate; GUI event stream was truncated; not combined with the earlier 37-share sample |
| [Owner GUI-filtered event evidence](VALIDATION_EVIDENCE/G1/desktop-alpha-owner-2026-11-29-gui-events.jsonl) | 242 selected real CLI events across POOL/SOLO CPU/CUDA; explicitly filtered by the GUI and not raw Miner JSONL |
| [Pool hashrate normalization follow-up](TECHNICAL_FOLLOWUPS/PEPEPOW_POOL_HASHRATE_NORMALIZATION.md) | Investigates effective difficulty × 2^32 against the PEPEPOW target baseline; no pool or miner accounting change made |
| [Ampere clock-profile candidates](benchmarks/ampere-clock-profile-candidates.md) | Owner-supplied clock settings to consider in a future benchmark; not measured or automatically applied |
| [CUDA Stratum process bridge](VALIDATION_EVIDENCE/G4/cuda-stratum-process-bridge-windows11-2026-11-28.md) | Bounded process bridge, cancellation, and full-digest CPU recheck contracts |
| [Native CUDA Stratum loopback](VALIDATION_EVIDENCE/G4/cuda-stratum-loopback-windows11-2026-11-28.md) | Physical Windows 11 RTX 3060 loopback evidence; this is not a real-pool test |
| [CUDA Stratum nonce cursor](VALIDATION_EVIDENCE/G4/cuda-stratum-nonce-cursor-windows11-2026-11-28.md) | Native Windows nonce coverage at UINT32_MAX and extranonce2 rollover |
| [Native evidence archive](VALIDATION_EVIDENCE/G0/) | Archived focused validation evidence |
| [Offline CLI usage](../tools/README.md) | KAT/search/replay build and test commands |
| [Coding agent rules](../AGENTS.md) | Security, evidence, and English documentation policy |

## Current boundaries

- **G0 Technical Validation — PASS.** Ubuntu 22.04/24.04 native Debug/Release parity and Windows Server validation passed; the prior Windows 11 physical acceptance remains 84/84 and Windows 10 remains Owner equivalence without a separate physical run. See the [formal technical sign-off](VALIDATION_EVIDENCE/G0/formal-g0-technical-validation-2026-11-27.md). **Distribution License Compliance remains pending before any package release**, as described in the separate [distribution gate](../THIRD_PARTY_NOTICES.md); technical PASS is not package clearance.
- **G1 — NOT PASSED.** Preserve the historical PR #40 Windows CPU/POOL run (1,000 answered replies: 992 accepted, 8 generic rejected, 0 Pool errors). Separately, the Owner GUI-filtered event report records 37/37 accepted across POOL/SOLO CPU/CUDA, with zero rejected events and 22/22 CUDA CPU rechecks. The four configurations are each below the 1,000-answered-share requirement; keep these samples separate from PR #40. Linux and live reconnect/failover remain unvalidated. See the [Owner report](VALIDATION_EVIDENCE/G1/desktop-alpha-real-pool-owner-2026-11-29.md) and [filtered event JSONL](VALIDATION_EVIDENCE/G1/desktop-alpha-owner-2026-11-29-gui-events.jsonl).
- [PR #22](https://github.com/edisontw/pepepow-miner/pull/22), [#24](https://github.com/edisontw/pepepow-miner/pull/24), and [#25](https://github.com/edisontw/pepepow-miner/pull/25) are merged. [PR #23](https://github.com/edisontw/pepepow-miner/pull/23) was closed after its frame-deadline change was verified in #22.
- [PR #21](https://github.com/edisontw/pepepow-miner/pull/21) carries the Core source reconciliation and OpenLibm source inventory. It does not approve redistribution or close Issue #1. [PR #19](https://github.com/edisontw/pepepow-miner/pull/19) added Windows-native parity CI. Earlier PRs #5, #7, #9, #10, #14, #16, #17, and #18 are also merged.
- **G2–G5 — NOT ACCEPTED.** The Windows Desktop Alpha package now has bounded Owner evidence for GUI-to-real-CLI POOL and SOLO across CPU/CUDA, but full user workflows, Linux GUI/tray, sleep/recovery, and long-duration acceptance remain open. CUDA has 10 accepted POOL and 10 accepted SOLO shares with 22/22 CPU rechecks; the native RTX 3060 loopback remains separate from real-pool evidence. Cross-platform GPU acceptance and G4 sign-off remain open. Distribution License Compliance remains pending before public package distribution; AMD remains deferred.
- **v0.1.3 follow-up:** PR #61 merged into main as `395f3989c641ac26f34ef8088e78c5e3be38b6a2` from exact head `5ec451290fb8f48c896108a39a879acc47201d74`; all 19 exact-head checks passed and the Codex review summary reported no findings. The WSL 24-hour localhost soak remains pending its scheduled one-shot verification; it does not change formal gate status.

The original chronological handoff is retained in [Git history at the pre-cleanup main commit](https://github.com/edisontw/pepepow-miner/blob/ebe03bed5ced88c4e11070b2e87eca57c05fce7b/docs/DEVELOPMENT_STATUS.md). Research notes and citation tokens are not independent consensus evidence.
