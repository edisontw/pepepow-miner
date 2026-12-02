# PEPEPOW Miner

**A native HooHash V110 CPU and GPU miner in development for PEPEPOW.**

PEPEPOW Miner aims to make mining on everyday Windows and Linux computers easier to start, understand, and control. The project prioritizes consensus correctness, reliable pool connectivity, a clear desktop interface, transparent performance metrics and responsible resource use.

[![Status: Desktop Alpha](https://img.shields.io/badge/status-Desktop%20Alpha-orange)](docs/DEVELOPMENT_STATUS.md)
![Algorithm: HooHash V110](https://img.shields.io/badge/algorithm-HooHash%20V110-blue)
![Target: Windows and Linux](https://img.shields.io/badge/target-Windows%20%7C%20Linux-lightgrey)

[PEPEPOW website](https://pepepow.net/) · [Development status](docs/DEVELOPMENT_STATUS.md) · [Research (English / Traditional Chinese)](docs/research/README.md) · [Issues](https://github.com/edisontw/pepepow-miner/issues)

> **Desktop Alpha v0.1.4 validation candidate — pre-release source only.** There is no supported public binary, installer or production release. Experimental real-pool operation has been demonstrated on an Owner's Windows machine, but formal pool, desktop, GPU and distribution acceptance remains open.

## For users

The current desktop Alpha is a Qt 6 application with a mock mode and an explicitly selected real Miner CLI backend. The interface supports English and Traditional Chinese, manual start/stop, POOL and pool-based SOLO, CPU and experimental NVIDIA CUDA selection, session statistics, read-only NVIDIA monitoring and sanitized diagnostic export. Mock mode does not mine or connect to a pool.

| What you want to do | Start here |
| --- | --- |
| Download a supported miner | No public binary is available yet. Watch [GitHub Releases](https://github.com/edisontw/pepepow-miner/releases). |
| Try the desktop mock interface from source | [Desktop Alpha build and usage guide](docs/GUI_ALPHA_DECISION.md) |
| Build/test the experimental command-line miner | [CLI tools and reproducible tests](tools/README.md) |
| Understand mining modes, compatibility and limits | [Current development status](docs/DEVELOPMENT_STATUS.md) and [roadmap](docs/ROADMAP.md) |
| Report a bug or contribute a test result | [GitHub Issues](https://github.com/edisontw/pepepow-miner/issues) |

Real mining is opt-in: select the actual CLI backend and mining mode, configure the endpoint and a public payout address, and explicitly start. Use bounded mode for controlled acceptance tests; continuous mode runs until an explicit stop or unrecoverable error. POOL and pool-based SOLO are distinct; SOLO here does not mean direct wallet/RPC solo mining. Accepted shares are not proof of a found block or payout.

## Current platform and feature status

Snapshot: 2026-12-02, current main [60fa41c](https://github.com/edisontw/pepepow-miner/commit/60fa41c043599162d336b300516865e5494bb085), which includes PR #82 from reviewed head `05425df2f669349f4f30600392760648a5721a79` (11/11 exact-head checks, Codex Review found no major issues) and PRs #83–#84's bundle preflight/evidence updates. The original executable input hashes were recorded from source head `8b335dc`; PRs #83–#84 did not change C/C++/CUDA build sources.

| Component | Evidence and limits |
| --- | --- |
| HooHash V110 (G0) | **Technical PASS**: independent full 32-byte parity, 10,000-case corpus and documented native CPU evidence. Distribution clearance is separate. |
| Windows CPU | Native Windows 11 technical evidence and experimental live pool operation. Windows 10 accepted by Owner equivalence, not a separate physical run. |
| Linux CPU | Native Ubuntu 22.04/24.04 technical evidence; full live-pool/product acceptance remains open. |
| CPU Stratum (G1) | Offline/mock transport, reconnect, failover, CPU workers and explicit bounded/continuous live operation implemented; formal G1 not accepted. |
| Desktop (G2) | The merged v0.1.4 candidate adds a manual opt-in CUDA engine selector and persistent-cache diagnostics; one-shot stays the default. Local Windows GUI regression passed 30/30. A 10-minute RTX 3060 persistent localhost stability run completed with descendant cleanup confirmed; it does not meet the 24-hour criterion. A local review-only bundle now has exact runtime closure, provenance, checksum/SBOM, and relocation smoke; Owner GUI acceptance, package-specific license review, clean-install, sleep/resume, native Linux desktop/tray and longer stability remain pending. |
| Beta / packaging (G3) | Review-only private candidate generated and smoke-tested; package-specific license/Owner review remains pending. Not accepted; no public binaries. |
| NVIDIA CUDA (G4) | Persistent and one-shot paths have focused RTX 3060 validation, 10,005 complete 32-byte digest comparisons and localhost loopbacks with full-digest CPU rechecks. Paired profiles are workload-specific and not a speedup claim. The 10-minute persistent localhost run adds bounded-session cleanup evidence; broader hardware/OS, process-attributed VRAM and longer stability evidence remain pending. |
| AMD (G5) | Planned; no validated HIP/OpenCL mining backend or supported-card claims. |

### Real-pool evidence (separate sessions)

| Session | Accepted | Rejected |
| --- | ---: | ---: |
| [Windows CPU POOL, historical bounded run](docs/VALIDATION_EVIDENCE/G1/windows11-cpu-pool-acceptance-2026-11-27.md) | 992 | 8 |
| [Desktop Alpha, four bounded CPU/CUDA POOL/SOLO configurations](docs/VALIDATION_EVIDENCE/G1/desktop-alpha-real-pool-owner-2026-11-29.md) | 37 | 0 |
| [Desktop Alpha v0.1.1, continuous RTX 3060 POOL](docs/VALIDATION_EVIDENCE/G1/desktop-alpha-v011-rtx3060-continuous-pool-owner-2026-11-29.md) | 258 | 6 |

The last session lasted 792.95 seconds and ended via the cooperative stop file. Its Owner-reported active search rate was 863.81 H/s, whole-session rate 70.06 H/s, and difficulty-weighted accepted work rate 31.98 H/s. The event stream was truncated; rejection causes remain unknown. These rates have different definitions and are not comparable performance guarantees. Do not aggregate these independent samples or interpret them as formal G1/G2/G4 acceptance.

## For developers

The host is C/C++ with CMake. The optional Qt Widgets GUI launches the existing miner CLI as a separate process and consumes sanitized structured events; it does not implement the consensus algorithm. CPU and experimental CUDA paths are tested against pinned Core/OpenLibm reference behavior.

To inspect and test the source:

```sh
git clone https://github.com/edisontw/pepepow-miner.git
cd pepepow-miner
cmake -S . -B build/contract -DHARNESS_CONTRACT_TESTS_ONLY=ON
cmake --build build/contract
ctest --test-dir build/contract --output-on-failure
```

The contract-only build is synthetic and does not establish HooHash correctness or live mining. For native reference builds, OpenSSL and pinned Core/OpenLibm inputs, follow the exact [development handoff](docs/DEVELOPMENT_STATUS.md) and [CLI guide](tools/README.md). The [Desktop Alpha guide](docs/GUI_ALPHA_DECISION.md) documents the optional Qt build and mock smoke test. For CUDA, see [CUDA Stratum integration](docs/CUDA_STRATUM_INTEGRATION.md). Do not treat planned commands in the historical research as current CLI syntax.

| Technical documentation | Purpose |
| --- | --- |
| [Documentation index](docs/README.md) | All current guides and evidence |
| [Architecture](docs/ARCHITECTURE.md) | Adopted host, protocol and backend decisions |
| [Roadmap](docs/ROADMAP.md) | G0–G5 acceptance gates |
| [Research verification ledger](docs/RESEARCH_LEDGER.md) | Source checks, corrections and assumptions |
| [G0 technical validation](docs/G0_TECHNICAL_VALIDATION.md) | Correctness requirements |
| [Source provenance and licensing](docs/sources/G0_PROVENANCE_LICENSE_ASSESSMENT.md) | Pinned lineage and distribution questions |
| [Contributor instructions](AGENTS.md) | Development, test and safety rules |

### Research library

Reports 01–03 are available in Traditional Chinese and separate English translations. Reports 04–06 are English Phase II research snapshots; report 07 is an explicitly reconstructed working report. Consult the research ledger and current architecture before applying any recommendation.

| Research topic | English report | Traditional Chinese |
| --- | --- | --- |
| Core HooHash and Stratum technical research | [English](docs/research/01_CORE_TECHNICAL_RESEARCH.en.md) | [繁體中文](docs/research/01_CORE_TECHNICAL_RESEARCH.md) |
| Architecture, GPU performance and QA | [English](docs/research/02_ARCHITECTURE_PERFORMANCE.en.md) | [繁體中文](docs/research/02_ARCHITECTURE_PERFORMANCE.md) |
| Product development plan | [English](docs/research/03_PRODUCT_DEVELOPMENT_PLAN.en.md) | [繁體中文](docs/research/03_PRODUCT_DEVELOPMENT_PLAN.md) |
| Persistent CUDA engine architecture | [Research 04](docs/research/04_PERSISTENT_CUDA_ENGINE.md) | — |
| HooHash V110 performance engineering | [Research 05](docs/research/05_HOOHASH_V110_PERFORMANCE_ENGINEERING.md) | — |
| Stratum scheduling and share quality | [Research 06](docs/research/06_STRATUM_SCHEDULING_AND_SHARE_QUALITY.md) | — |
| Cross-platform lifecycle, security and distribution | [Reconstructed Research 07](docs/research/07_CROSS_PLATFORM_LIFECYCLE_SECURITY_DISTRIBUTION.md) | — |

See the [research-to-implementation decision matrix](docs/RESEARCH_LEDGER.md#research-to-implementation-decision-matrix) for current disposition and evidence limits.

## Safety, privacy and licensing

The project requires only a public payout address for mining, never a seed phrase or private key. Mining must start explicitly. Background operation is visible and user-controlled. External telemetry, remote control and automatic clock/voltage changes are not default features. Local GPU monitoring is distinct from transmitting telemetry. Review diagnostics before sharing.

Zero developer fees are a proposal, not a confirmed release policy; miner and pool fees will be disclosed separately for a future release. No earnings or performance guarantees are made.

PEPEPOW Core is the consensus reference and independent implementations/tests are used for validation. Third-party attribution and license obligations must be respected. A final repository-wide redistribution license is not asserted; exact-package Distribution License Compliance remains a release blocker. See [third-party notices](THIRD_PARTY_NOTICES.md) and the [source assessment](docs/sources/G0_PROVENANCE_LICENSE_ASSESSMENT.md).

Bug reports, reproducible test results and contributions based on appropriately licensed sources are welcome. Include source SHA, OS, hardware/driver, exact commands, observed vs expected behavior and sanitized evidence. Never post payout logins, tokens, seed phrases or private keys.
