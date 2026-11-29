# PEPEPOW Miner — Product development plan

[Traditional Chinese original](03_PRODUCT_DEVELOPMENT_PLAN.md) · [Current development status](../DEVELOPMENT_STATUS.md) · [Roadmap](../ROADMAP.md)

> Version: 2026-11-04 · Status: **Planning document / not implemented at the time** · Scope: Windows 11 x64 and Ubuntu 22.04/24.04 x64 (initial targets, not verified support at the time).
> Project: edisontw/pepepow-miner · Related: docs/G0_TECHNICAL_VALIDATION.md, docs/ROADMAP.md.
> This English translation preserves the original historical plan, not today's product status. Subsequent adopted decisions and evidence supersede proposals. Planning does not imply completion; conjecture does not establish protocol facts.

## 0. Status, scope and decision discipline

As of 2026-11-04, the repository contained only README and G0/roadmap planning documents, **no usable miner, completed hash parity, actual accepted-share evidence or official releases**. Roadmaps, competitor comparisons and designs must not be interpreted as implemented. Each later phase must submit reproducible tests and primary evidence.

**Confirmed from the repository at the time:**

- Gates: G0 native CPU HooHash V110 correctness → G1 CPU Stratum CLI → G2 desktop MVP → G3 Beta release; NVIDIA G4 and AMD G5 have separate gates.
- G0 requires an independent reference for at least **10,000 complete 32-byte hashes**, run natively on Windows 11 x64 and Ubuntu 22.04/24.04 x64; intentionally corrupting the last digest byte must cause a nonzero exit.
- G1 requires real pool-accepted shares, traceable Stratum events and controlled error cases. An accepted share does not mean a block was found or payment received.
- Only public payout addresses are handled; never request seed phrases or private keys. Users must explicitly start mining. POOL and pool-based SOLO must not be automatically interchanged.
- Historical source SHAs: `MattF42/PePe-core@38e801428688dfd0aee272b4a91819ac1a13ab4e` and `edisontw/pool-pepepow@c1298d7b40e5e9fd39f76af179c6e10a1c313147`. These were **not** locked dependency versions of this repository.

**Unverified / must not assume:** exact algorithm serialization and difficulty baseline, Stratum dialect, latest Core/pool commits, reference implementation license and redistribution rights, GPU backends, supported cards, GUI framework, native Windows AMD monitoring, power-control permissions and actual pool yield APIs. Record decisions in research logs and ADRs; pass the relevant gate before production code.

**Product vision:** a PEPEPOW-specific Mining Assistant, not just another miner with hashrate charts. Core promise: **one-click start, preflight before mining, explainable share quality, safe recovery, measurable efficiency, consistent CLI/GUI**.

## A. Competitor research, UX gaps and differentiation

### A1. Competitor capability matrix (public documentation snapshot, 2026-11-04; not comprehensive hardware testing)

| Competitor | Strengths / existing capabilities | UX and lessons | Mistakes to avoid |
| --- | --- | --- | --- |
| **HTN Miner** | HooHash V110, CPU/GPU paths, GPU selection, JSON config, backup Stratum, autotuner, pool-side hashrate, stale-work/clock-skew handling | CLI/config oriented; public FAQ described Windows mainly via WSL and no planned native Windows build (recheck later) | Backup pools, autotuning and hashrate display are not unique innovations; differentiate through native Windows/Linux installation and fault explanations |
| **Hoominer** | CLI oriented; public README lists CPU, OpenCL and CUDA execution paths | Verify backend by coin and version: public v0.4.1 PEPEPOW row listed CPU/OpenCL; full PEPEPOW CUDA support cannot be inferred | Do not equate having a CUDA module with verified PEPEPOW CUDA |
| **XMRig** | JSON config, offline benchmark, HTTP API with restricted permissions | Mature headless and programmable interfaces; API defaults to localhost and can use a token | Do not merely copy HTTP API; ensure safe defaults, CLI parity and observability |
| **GMiner** | Watchdog, failover, per-GPU temperature/power/efficiency, browser statistics | Rich GPU telemetry and maintenance options | Temperature/power displays are not differentiation; provide root-cause diagnostics and safe recovery |
| **lolMiner** | Benchmark, share-latency-triggered failover, watchdog, browser GUI | Advanced network resilience and operation visibility | Do not claim leadership merely from GUI, benchmarking and failover; focus on PEPEPOW-specific health checks and evidence |

This compares functionality and UX, not guaranteed PEPEPOW or GPU/OS compatibility. Confirm support against official version matrices and tests. Sources appear at the end.

### A2. Market gaps and priorities

Ranking criteria: **ability to address actual mining failures > PEPEPOW specificity > acceptance after G0/G1 > maintenance cost > visual appeal**. P0 = MVP essential; P1 = reliability/efficiency release; P2 = advanced release.

| Rank | Feature | Priority | Differentiation / acceptance outcome |
| ---: | --- | :---: | --- |
| 1 | Share Doctor | P0 | Classify reject/stale/duplicate/local verify failure/network timeout/driver reset, with source events, confidence and suggestions |
| 2 | PEPEPOW Readiness Check | P0 | Preflight wallet, pool, protocol, clock skew, device capability, permissions and network; do not claim readiness on failure |
| 3 | Safe Adaptive Efficiency | P1 | Optimize Hash/Watt, effective accepted work, temperature and stability jointly; rollback; no tuning without measurement |
| 4 | Recovery Ladder | P1 | Reconnect → same-mode backup pool → isolate failing worker → bounded restart; preserve reasons and counts |
| 5 | Activity-Aware Mining | P1 | Performance/Balanced/Interactive/Pause; defer automatic game/video detection until platform evidence exists |
| 6 | Pool Health Intelligence | P1 | Latency, stale/rejects, disconnects, recovery history, sample size and hysteresis; never cross POOL/SOLO |
| 7 | Baseline/Regression Benchmark | P1 | Compare fixed driver, version, settings and hardware conditions; avoid performance regressions |
| 8 | Per-GPU Health Fingerprint | P1 | Per-card hashrate, power, temperature, share quality, errors and missing capabilities |
| 9 | Diagnostic Evidence Pack | P0 | Export de-identified events, environment, config summary and tests; preview before sharing |
| 10 | Mining Health Score | P0 | Healthy/Degraded/Action Required; disclose weights, sources, samples and missing values |
| 11 | Electricity/Yield Analytics | P2 | Distinguish measured/estimated power, pool rewards, coin price and fee sources |
| 12 | Multi-rig Fleet | P2 | Secure device enrollment, read-only aggregation, least-privilege remote operations, revocable keys |
| 13 | Native Windows/Linux Packaging | P0 | Native installation without WSL, clear permissions, uninstall and autostart choices |
| 14 | Consistent GUI/CLI behavior | P0 | Shared command/service layer and state machine; reproducible headless use |

### A3. Five priority PEPEPOW-specific features

**F1 Readiness Check (P0)**  
Break connectivity down into wallet format → DNS → TCP → TLS (where applicable) → Stratum handshake/authorization → algorithm/profile/target compatibility → GPU/CPU capability → clock skew. Display pass/warn/fail/unknown and supporting evidence. Do not infer pool acceptance without an actual submitted share.

**F2 Share Doctor (P0)**  
Create a correlation ID for each submission and associate job ID, target, local verification, send time, pool response and retry/failover. Separate confirmed diagnoses from possible causes. Do not attribute every stale share to networking or every pool rejection to a local hash error.

**F3 Safe Adaptive Efficiency (P1)**  
Enable only when trustworthy power/temperature readings and GPU correctness/stability baselines exist. Start with read-only suggestions and conservative in-app load/thread adjustments. Power limit, clock or voltage changes require independent safety review, explicit consent, hardware allowlists and rollback.

**F4 PEPEPOW Pool Health Intelligence (P1)**  
Observe endpoint latency, effective share ratio and disconnect frequency within the same mining mode and payout address. Require minimum sample sizes, cooldown and hysteresis to avoid ping-pong switching. Distinguish pool-side from local hashrate.

**F5 Evidence Pack + Health Score (P0)**  
Export configuration summaries, platform data, event timelines, check results and logs stripped of sensitive information. Health scores must trace to specific rules; missing telemetry is not evidence of good health.

## B. Feasibility, value, risks and platform strategy

### B1. Feature evaluation matrix

Feasibility is an **engineering estimate**, not completed proof. Platform differences require actual hardware verification.

| Feature | User value | Feasibility / dependencies | Main risks and safeguards | Phase |
| --- | --- | --- | --- | --- |
| First-run wizard | High: fewer configuration errors | High; wallet/pool schema, discovery, Stratum preflight | Never request private keys; authorize preflight and mining separately | MVP |
| One-click start/stop | High: shortest workflow | High; reliable mining state machine | Explicit start, predictable stop, resource limits; no hidden mining | MVP |
| Benchmark | High: compare devices | Medium; CPU correctness, then GPU; fixed input/environment | Do not trade incorrect hashes for H/s; warn about sustained full load | MVP basic, P1 regression |
| Dashboard | Medium-high: observability | High; events and snapshots | Separate local/pool hashrate and accepted/rejected/stale; sample timestamps | MVP |
| Efficiency mode | High: electricity and heat | Medium-low; telemetry and GPU correctness | Separate estimated and measured power; conservative defaults, rollback, allowlist | P1 |
| Gaming/interactive mode | Medium-high: everyday use | Medium; manual profiles first, activity detection later | False detections, stutter and frequent switching; cooldown, override | P1 |
| Failover | High: availability | High after G1 state machine | Never change mode/address; delay and cooldown | MVP basic, P1 intelligent |
| Error diagnosis | High: lower support burden | Medium; structured events and fixtures | Avoid misdiagnosis; attach evidence, confidence and next step | MVP |
| Multi-GPU | High: practical rigs | Medium after GPU backend | Isolate single-card failure, stable device IDs, driver compatibility | After GPU gate |
| Multi-rig | Medium: advanced users | Medium-low; secure enrollment/network design | Remote attack surface, credential leaks, command authorization | P2 |
| Profitability | Medium: decision information | Medium-low; trustworthy pool/network/price/fee sources | Price volatility and estimation error; no profit guarantee | P2 |
| Local API | High: automation | High after application services | Localhost, read-only, token and rate limits by default | P1 |
| Remote API/alerts | Medium-high: unattended use | Medium; TLS, authentication, audit | Off by default; no 0.0.0.0 exposure or sensitive config transfer | P1/P2 |
| Tray/background | Medium-high: desktop operation | High; platform GUI framework ADR pending | Show mining clearly; distinguish exit and stop | MVP/P1 |
| Autostart | Medium: convenient restart | High; native OS mechanisms | Off by default; login launch is not consent to mine | P1 |
| CLI/headless | High: Linux/remote hosts | High; decoupled core/UI | Safe stop, validation, nonzero exit, secret redaction | G1 onward |

### B2. Platform and hardware support matrix

| Category | Windows 11 x64 | Ubuntu 22.04/24.04 x64 | Conditions to enable |
| --- | --- | --- | --- |
| Native CPU hash/CLI | G0/G1 target, unverified at snapshot | G0/G1 target, unverified at snapshot | Complete KAT, real accepted shares |
| GUI, tray, installer | G2/G3 target | G2/G3 target; test desktop variations | Clean install, sleep/restart, uninstall |
| NVIDIA GPU mining | G4 pending | G4 pending | CUDA ADR, per-device parity, real shares, 24h |
| NVIDIA telemetry | Evaluate NVML | Evaluate NVML | Test driver/API; unsupported fields N/A |
| AMD GPU mining | G5 [TBD] | G5 [TBD] | OpenCL/HIP ADR and physical hardware tests |
| AMD telemetry/control | **[TBD]**; do not assume native Windows AMD SMI | Evaluate AMD SMI/driver support matrix | Validate per model; degrade to read-only or N/A |
| ARM64, Windows 10, other Linux | Not initial commitments | Not initial commitments | Independent build, parity and runtime evidence |

NVIDIA NVML offers Windows/Linux GPU state, utilization, temperature and power, but individual fields depend on GPU/driver support. AMD SMI documentation mainly targets Linux bare metal/VM; the WSL route has separate experimental restrictions. Do not assume AMD feasibility from NVIDIA evidence.

### B3. Proposed architecture (**layering recommended; implementation technology undecided at the snapshot**)

`Mining Core → Platform Services → Application Services → CLI / Desktop GUI / Local API`

- **Mining Core:** reference adapter, nonce/search, share verifier, Stratum state machine and worker scheduling; GUI must not modify nonce or target directly.
- **Platform Services:** CPU/GPU discovery, telemetry, OS lifecycle, notifications, secure config, paths and log rotation.
- **Application Services:** profiles, start/stop, readiness, share doctor, recovery, benchmark and health score; shared state machine and typed events.
- **Surfaces:** CLI, GUI and localhost API use one command layer; Linux headless has no GUI dependency.
- **Data model:** versioned config, structured JSONL events, session ID, job/share correlation ID, metrics snapshots; persistence such as SQLite requires an ADR.

**Candidates, not locked:** C/C++ + CMake native core, Rust manager, Tauri 2 + TypeScript GUI, SQLite, CUDA/OpenCL/HIP. Decide by licensing, maintenance, portability, package size, crash isolation and measured performance, not merely because a technology is listed.

**State machine:** `Idle → Preflight → Ready → Starting → Mining → Degraded / Recovering → Stopping → Idle`, with Error as another state. Record and test every transition; no automatic Idle-to-Mining without user consent.

### B4. Non-negotiable security, privacy and stability rules

1. Accept only payout addresses, never private keys, seed phrases or wallet RPC credentials; verify address rules against current Core.
2. Start mining only through explicit action; no covert mining at startup/login; UI/tray/CLI can stop promptly.
3. Pool failover stays within the same mode and payout identity; never automatically switch POOL ↔ pool-based SOLO.
4. API off by default or bound only to 127.0.0.1; authenticate and authorize writes; remote features require separate opt-in, audit and revocation.
5. Telemetry, error reporting, benchmark submission and cloud synchronization off by default; disclose data types and purposes first.
6. Redact wallet identifiers (partial suffix may remain for identification), tokens, hostnames, IPs and personal data in logs/diagnostics; preview before sharing.
7. Power, temperature and clock control require hardware capability and user consent; default read-only, no automatic overclock/voltage changes.
8. Recovery has limited attempts, backoff, cooldown and manual stop; no unlimited restart or unauthorized system reboot.
9. Unknown algorithm, difficulty, endianness or Stratum fields are blocked-research; do not implement guesses.
10. Signatures, checksums, SBOM, license notices, release reproducibility and supply-chain scanning are formal release gates.

## C. PEPEPOW UX: main flows and wireframes

### C1. First-use workflow

Welcome/risk explanation → detect device and OS capability → enter payout address → select POOL or pool-based SOLO (explicit explanation) → configure endpoint → Readiness Check → conservative benchmark (skippable) → display resource mode and expected impact → user selects Start mining.

A failed preflight must show the specific obstacle and actionable correction, not one-click start success. When connected but no shares have been accepted, display Connected; mining results not yet confirmed.

### C2. First launch / Readiness Check

```text
┌────────────────────────────────────────────────────────────────────┐
│ PEPEPOW Miner                               Step 4/5 · Readiness  │
├────────────────────────────────────────────────────────────────────┤
│ Payout address  ✓ Meets verified format rules    [Masked address]  │
│ Mode            ✓ POOL (no automatic switch to SOLO)               │
│ DNS/TCP         ✓ Connected                     Latency [measured] │
│ Stratum         ? Handshake/authorization pending [Retry] [Proof]  │
│ Algorithm       ? Profile not yet verified by G0/G1                 │
│ GPU             — Disabled / no support evidence yet               │
│                                                                    │
│ Status: not ready; complete protocol validation first              │
│ [Back to settings] [Export diagnostics]       [Start (disabled)]   │
└────────────────────────────────────────────────────────────────────┘
```

### C3. Everyday dashboard: health first, numbers second

```text
┌────────────────────────────────────────────────────────────────────┐
│ PEPEPOW Miner       ● Mining / Degraded           [Pause] [Stop]   │
├────────────────────────────────────────────────────────────────────┤
│ Mining Health: DEGRADED  Reason: recent increase in stale shares   │
│ Hashrate [local H/s] Accepted [n] Stale [n] Rejected [n]            │
│ Power [W / N/A] Efficiency [H/W / N/A] Sample [time]                │
├────────────────────────────────────────────────────────────────────┤
│ Device       H/s       Temp     Power      Shares      Status      │
│ CPU #0       ...       N/A      N/A        ...         Mining      │
│ GPU #0       ...       ...      ...        ...         Healthy     │
├────────────────────────────────────────────────────────────────────┤
│ Share Doctor: 2 traceable events                                   │
│ 14:02 Stale   Job expired / pool response       [Evidence] [Advice]│
│ 14:07 Timeout TCP disconnected once             [Retry history]   │
│ [Full timeline] [Export Evidence Pack] [Settings]                   │
└────────────────────────────────────────────────────────────────────┘
```

All bracketed values are UI placeholders, not results. Show N/A for missing telemetry; never invent numbers. Label local hashrate, pool-side estimates and effective difficulty-weighted work separately.

### C4. Share Doctor / Recovery Ladder

```text
┌────────────────────────────────────────────────────────────────────┐
│ Share Doctor / Session 2026-11-04-...                              │
├────────────────────────────────────────────────────────────────────┤
│ Issue: increased stale shares    Confidence: medium (limited data) │
│ Evidence: job=...; sent=...; pool response=...; RTT=...             │
│ Possible causes: delayed work update, network instability, or      │
│                  worker did not discard old job promptly           │
│ Action: reconnect 1/3; retry in 30 s; mining mode unchanged         │
│ Advice: check system clock, pool latency, clean_jobs handling      │
│ [Raw events] [Disable automatic recovery] [Export evidence]        │
└────────────────────────────────────────────────────────────────────┘
```

### C5. CLI/headless behavior contract (provisional commands)

```text
pepepow-miner doctor --config ./miner.json
pepepow-miner benchmark --device cpu --duration 60s
pepepow-miner start --config ./miner.json --profile balanced
pepepow-miner status --json
pepepow-miner stop
pepepow-miner export-diagnostics --redact
```

Lock CLI flags, JSON schema and exit codes via ADR during G1/G2. Proposed exits: 0 success, 2 configuration error, 3 network/protocol error, 4 device unavailable, 5 correctness failure. These examples are not existing commands.

## D. Executable roadmap, dependencies and acceptance

### D1. Relationship to existing G0–G5

**docs/ROADMAP.md is the primary source of delivery gates.** M0–M9 below decompose product work and cannot bypass G0/G1 or declare GPU support early. Main dependency: M0 → M1(G0) → M2(G1 mock) → M3(G1 live) → M5(platform) → M6(G2 MVP) → M7(G3 reliability/beta) → M8(adaptive) → M9(fleet). M4(G4/G5 GPU) proceeds separately after M1/M3 correctness gates; before completion, GUI should show only verified CPU capabilities.

| Milestone | Deliverables | Explicit acceptance / prohibited claims |
| --- | --- | --- |
| M0 Research Lock | RESEARCH_LEDGER.md, ASSUMPTIONS.md, source/license list, protocol fixtures, ADR backlog | Verify latest Core/pool SHAs and licenses; unknowns TBD; no guessed algorithm |
| M1 Correctness Harness = G0 | Native CPU harness, KAT, differential comparison, build manifests | ≥10,000 full 32-byte parity; corrupt last byte to force failure; native Windows 11 + Ubuntu 22.04/24.04 |
| M2 Stratum State Machine | subscribe/authorize/job/target/submit/reconnect, mock pool | Pass endianness, difficulty boundary, clean_jobs, old job, duplicate, timeout and applicable TLS fixtures |
| M3 Live Interoperability = G1 | Actual CPU CLI interoperability with PEPEPOW pool | Accepted responses, traceable replies/rejects, long soak; at least 1,000 answered shares per main configuration before assessing reject rate (controlled low difficulty allowed) |
| M4 GPU Backend = G4/G5 | GPU ADR, device selection, local verification, isolation and telemetry | Per OS/card/driver parity, real accepted shares, 24h observation; no unsupported claims |
| M5 Cross-platform | Windows/Linux native CI, configuration schema, platform abstraction | Clean build/run, config migration, error exits, reproducible environment; unverified AMD telemetry N/A |
| M6 Desktop MVP = G2 | Wizard, one-click, health dashboard, Share Doctor, basic benchmark, CLI parity, diagnostics | Clean install; stop, sleep/resume, disconnect recovery; 24h per OS; English/Traditional Chinese; no sensitive leaks |
| M7 Reliability/Beta = G3 | Recovery ladder, same-mode failover, tray, local API, Linux service, packaging | Reproducible build, checksum/SBOM/notices, install/uninstall, API security, release notes, support matrix |
| M8 Adaptive | Baseline/regression, safe efficiency, interactive profiles | Reproducible same-hardware comparison, thermal/power boundaries, rollback, no-telemetry degradation |
| M9 Advanced | Fleet, remote alerts, yield analysis, signed update if adopted | Opt-in, authentication, revocation, audit, threat model, rollback; no guaranteed profit |

**MVP definition:** mine correctly, understand what is happening, and fail clearly. MVP excludes automatic voltage control, cloud accounts, centralized multi-rig control, automatic game detection, direct wallet/RPC SOLO, multi-coin trading and unverified GPU families.

### D2. Proposed GitHub issues (recommended order)

Each issue must specify Goal, Context, In scope, Out of scope, Acceptance criteria, Test commands, Human validation and Evidence required in PR.

| ID | Proposed title / label | Dependencies | Completion evidence |
| --- | --- | --- | --- |
| R-001 | Pin Core/pool sources, licenses and algorithm facts · research | None | SHA, file inventory, license, source links, TBD |
| R-002 | Complete 32-byte KAT + negative test · correctness | R-001 | Fixed vectors, corrupt last byte and fail |
| R-003 | Windows/Linux native harness + CI · platform | R-002 | Native logs on three target OS versions, 10k parity |
| S-001 | Stratum dialect and difficulty/target fixtures · protocol | R-001 | Source references, byte-level golden fixtures |
| S-002 | Mock pool Stratum state machine · protocol | S-001, R-003 | clean_jobs/reconnect/reject/duplicate tests |
| S-003 | CPU CLI real accepted-share interoperability · integration | S-002 | Pool responses, session logs, soak report |
| A-001 | Versioned config + secret redaction · security | S-002 | Schema, migration, redaction tests |
| A-002 | Readiness Check / CLI doctor · ux | S-003, A-001 | pass/warn/fail/unknown fixtures |
| A-003 | Share Doctor event taxonomy · diagnostics | S-003 | Correlation ID, fixtures for reject types |
| A-004 | Application command/state layer · architecture | S-003 | CLI/GUI contract, stop/timeout tests |
| U-001 | Desktop first-run wizard + one-click · gui | A-002, A-004 | Clean install, explicit consent, start/stop E2E |
| U-002 | Dashboard + evidence export + i18n · gui | A-003, A-004 | Screenshots, redaction, English/Traditional Chinese |
| P-001 | GPU backend ADR / CUDA proof-of-concept · gpu | R-003, S-003 | Per-device parity, physical GPU accepted shares |
| P-002 | AMD backend/telemetry capability matrix · gpu | R-003, S-003 | Capabilities/gaps per OS/card/driver |
| L-001 | Failover/recovery ladder · reliability | S-003 | Same-mode guarantees, backoff/cooldown/limit tests |
| L-002 | Native installer/tray/service + release pipeline · release | U-001, U-002 | Install/uninstall, checksum, SBOM |
| E-001 | Benchmark baseline + adaptive efficiency · performance | P-001 or verified CPU path | Reproducible measurements, rollback, thermal safety |
| F-001 | Fleet threat model + opt-in API · security | L-002 | Authentication/authorization, revocation, rate limit, audit |

### D3. GitHub governance and CI/CD

- **Branches:** keep main readable and reproducible; short-lived feature branches and PRs. Protect main with required checks, review and no force pushes, subject to actual repository permissions and plan.
- **Labels:** research, blocked-research, correctness, protocol, gpu, platform, security, gui, reliability, release, performance, documentation; add P0/P1/P2 and M0...M9.
- **CI matrix:** Windows runner corresponding to Windows 11, Ubuntu 22.04/24.04; compiler/debug/release; lint, unit, KAT, mock-Stratum, config schema, security scan and artifact hash. Hosted runners do not replace designated physical GPU/driver acceptance.
- **Test layers:** unit (serialization/target/nonce) → deterministic KAT → mock pool fault injection → native OS integration → real accepted shares (human-approved, controlled workload) → GPU hardware/soak → package smoke test.
- **Release:** version/changelog, support matrix, source SHA, third-party notices, SBOM, checksums, reproducible build instructions, install/uninstall tests, signatures when a secure key process exists. Green CI does not replace real accepted-share evidence.
- **Blockers:** any hash mismatch, unexplained share verification failure, private-key request, unauthorized automatic mining or default-open remote API.
- **Measurement quality:** report hardware, driver, OS, compiler, configuration, duration, sample size, power source and variance with hashrate. Do not compare improvements across different conditions.

### D4. Long-term AI coding agent contract

**Each iteration:**

1. Read latest main, README.md, docs/ROADMAP.md, docs/G0_TECHNICAL_VALIDATION.md, this plan, AGENTS.md if present, open issues and ADRs.
2. Find the **next smallest unaccepted deliverable**; select one bounded issue and list dependencies, facts, unknowns and acceptance commands first.
3. If algorithm constants, Stratum fields, difficulty formula, licensing or GPU behavior are missing, stop guessing, record blocked-research and source requirements; never put assumptions into production code.
4. Small commits: test/fixture → implementation → Windows/Linux CI → evidence → PR. Update ADR first when changing consensus, API, schema or GPU backend.
5. PR includes commands/output, platform/hardware, limits, failures, licensing differences and performance data where applicable. Without hardware or pool authorization mark pending, not passed.
6. Update issue, research ledger and roadmap at iteration end; avoid repeated research and technology-stack churn.

**Suggested persistent documents:**

- AGENTS.md: objectives, safety boundaries, commands, test gates, issue/PR rules.
- docs/RESEARCH_LEDGER.md: external facts with source URL, commit, date, confidence, affected modules and recheck triggers.
- docs/ADR/: GPU backend, GUI framework, telemetry provider, config format, API transport, updater decisions, alternatives and rollback.
- ASSUMPTIONS.md: PROVISIONAL / VERIFIED / REJECTED; require evidence for any upgrade.
- docs/VALIDATION_EVIDENCE/: KAT, native build logs, mock pool, accepted shares, GPU/driver matrix, 24h soak and release checksums.

**Human approval gates:** prolonged real-pool mining, physical GPU support claims, thermal/power/clock tuning, remote write APIs, installer/background/autostart, release signing, update mechanisms. Parser/unit/mock/config/docs/CI work can be highly automated.

### D5. Phase acceptance record template

```text
Issue:
Commit SHA / branch:
Target milestone:
Source references + pinned SHAs:
OS / architecture / compiler / driver / device:
Test commands:
Expected result:
Actual result (PASS / FAIL / PENDING):
Raw log / fixture / screenshot / pool response location:
Known limitations and blocked research:
Human validation / approval:
```

## E. Near-term work and open questions

**Next engineering deliverable at the time: G0/M0–M1, not GUI or GPU dashboards.** Pin the latest Core and pool reference SHAs, licensing and complete 32-byte known-answer tests; then build native Windows/Linux harnesses. A historical assessment found that pool verify_known_vector.c compared only the first eight bytes and returned 0 even on mismatch; recheck the source before relying on exit 0 as parity evidence.

Open questions:

1. What is the current PEPEPOW Core byte-level reference for the HooHash V110 variant, header80/nonce/seed/cache, FP64 and OpenLibm semantics?
2. What are the current PEPEPOW pool Stratum dialect, difficulty baseline, target endian, clean_jobs, submit response and pool-based SOLO endpoint specifications?
3. Which third-party sources allow source reuse, static linking, binary redistribution and signed releases?
4. What are the native Windows/Linux GPU driver/API support matrices and actual AMD telemetry capabilities?
5. Are there maintainable official specifications for PEPEPOW address checksums, pool/network data sources and yield estimation APIs?
6. Under what test and maintenance costs should GUI framework, service management, local API transport, database and updater be selected?

Keep unanswered questions as **[TBD]**; should/probably is not release acceptance.

## References and verification entry points

Use these to pin versions and recheck each issue/ADR. Competitor capabilities change with versions and do not establish verified support in this project.

- [This repository](https://github.com/edisontw/pepepow-miner), [G0 validation](../G0_TECHNICAL_VALIDATION.md), [roadmap](../ROADMAP.md)
- [PEPEPOW mining](https://pepepow.net/mining/), [Lab Pool](https://pool.pepepow.net/)
- [PEPEPOW Core](https://github.com/MattF42/PePe-core), [pool reference](https://github.com/edisontw/pool-pepepow)
- [HTN Miner](https://htn.foztor.net/), [Hoominer](https://github.com/HoosatNetwork/hoominer)
- [XMRig miner](https://xmrig.com/docs/miner/), [API](https://xmrig.com/docs/miner/api), [benchmark](https://xmrig.com/docs/miner/benchmark)
- [GMiner](https://github.com/develsoftware/GMinerRelease), [lolMiner](https://github.com/Lolliedieb/lolMiner-releases)
- [NVIDIA NVML](https://docs.nvidia.com/deploy/nvml-api/latest/index.html)
- [AMD SMI](https://rocm.docs.amd.com/projects/amdsmi/en/latest/), [experimental WSL route](https://rocm.docs.amd.com/projects/amdsmi/en/develop/how-to/amdsmi-wsl-mode.html)
- [GitHub Actions matrix](https://docs.github.com/en/actions/how-tos/write-workflows/choose-what-workflows-do/run-job-variations)
- [GitHub rulesets](https://docs.github.com/en/repositories/configuring-branches-and-merges-in-your-repository/managing-rulesets/available-rules-for-rulesets)
- [OpenAI Codex workflow](https://openai.com/business/guides-and-resources/how-openai-uses-codex/)

---

**Document maintenance rule:** when adding features, changing priorities or upgrading technical assumptions, update sources, ADRs, issues and acceptance gates together. Only actual passing evidence can mark a milestone completed.
