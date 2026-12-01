# Research 07 — Cross-platform Lifecycle, Security and Distribution

**PEPEPOW Miner | 2026-11-30 | Implementation research / reconstructed working report**

Suggested repository location: `docs/research/07_CROSS_PLATFORM_LIFECYCLE_SECURITY_DISTRIBUTION.md`

**Status:** advisory, not a release authorization, legal opinion, implementation change, or formal G1–G5 acceptance. The original Deep Research attachment was inaccessible; this is a newly reconstructed document, not a byte-identical recovery. No repository changes or new runtime experiments were performed. Scope is lifecycle, integration, defensive security and distribution; hashing optimization, protocol design and performance profiling belong to Research 04–06 (their full texts were not retrieved, so exact overlap was not checked).

## 1. Executive summary

Keep Qt Widgets and the existing separate CLI architecture. The immediate priority is reliable containment of the entire miner process tree, not additional hashrate optimization or a public installer. Current cooperative stop is useful but cannot establish that GPU engines and CPU oracle descendants disappear when the GUI or CLI crashes. On Windows 10/11, use a per-session Job Object configured with kill-on-last-handle-close and assign the child at creation using the supported job-list process attribute. A suspended-create/assign/resume approach is a possible compatibility path, but has a creator-crash gap between creation and assignment; do not claim equivalent safety without closing and testing that gap. On Ubuntu, prefer a supervised, per-session systemd user service/cgroup with bounded shutdown; a process group and parent-death signal are complementary mechanisms, not equivalent to cgroup containment. Explicit consent, visible mining state and no automatic restart are mandatory product invariants.

The private Owner bundle has a meaningful start on dependency inventory and relocation tests. Its PE import checks are not a proof of runtime loader resolution or redistributability. Do not distribute the existing private package publicly. First establish exact dependency closure, license/source obligations, clean-machine behavior, process-tree cleanup, and an authenticated release manifest. Do not block local development on unresolved public distribution obligations that are already separately tracked.

## 2. Evidence and repository audit

### 2.1 Evidence classification

- **S — inspected source:** facts directly observed in repository files retrieved at the pinned PR HEAD for this reconstruction.
- **R — recorded result:** experiment or status reported by repository/PR evidence, not independently rerun here.
- **I — inference:** engineering concern inferred from inspected source or API semantics; not a demonstrated defect/exploit.
- **P — proposal:** design, test or threshold to implement and review; not current behavior.
- **U — unknown:** missing artifact, coverage or decision; no pass implied.

Historical preflight from the preceding research session: main `3f0b6b1a3f141328694b0fad19ce9cfcb921130d`; PR [#61](https://github.com/edisontw/pepepow-miner/pull/61) open, draft and unmerged; HEAD `5ec451290fb8f48c896108a39a879acc47201d74`. Files below were retrieved at that immutable HEAD during reconstruction; current branch status was not independently refreshed a second time. Main and PR evidence must not be conflated.

### 2.2 Audit findings

| Area | Evidence | Finding / follow-up |
|---|---|---|
| GUI process adapter | S: `gui/live_cli_backend.cpp`, `.h` [R1] | Owns QProcess, checks executable exists, uses absolute executable path, separate argument list, executable directory as CWD, inherited environment plus payout login, temporary stop file. No Job Object, cgroup or process-group setup is present in this adapter. |
| Stop | S [R1] | `request_stop()` writes `stop.request`; failure emits diagnostic. Direct QProcess state defines `is_running()`. No tree-empty proof or forced tree termination in adapter. Audit other process launchers before claiming global containment absence. |
| Startup | S [R1] | Device/mode/extranonce/resource bounds checked; start returns after invoking asynchronous QProcess start. Require separate containment-ready, process-ready and mining-ready states. |
| IPC | S [R1] | 64 KiB stdout line, 16 KiB stderr line, 8 KiB chunks, 64 KiB read turns; malformed/nonobject JSON suppressed; top-level allowlist; requires nonempty event name; payout string replacement. Positive baseline, but per-event types, nested value limits, state transitions and actual QProcess-buffer memory limits need validation. |
| Diagnostics | S/R [R1,R2] | Lifecycle timing; design record reports 1,000 visible log blocks and 4 MiB rotating export spool. Verify combined queue, disk and CPU bounds under sustained hostile output; literal redaction is not comprehensive secret detection. |
| Tray and consent | R [R2] | Mock default, explicit CLI Start, tray Hide keeps session running with notice; Stop/Exit cooperate; no auto-start intended. Native Windows tray test recorded. Verify actual process termination, not merely UI closure. |
| Windows package | S [R3,R4] | `windeployqt`, explicit UCRT64 DLLs, local System32 VC runtime copies, recursive PE import-name check, pacman package provenance, license files, SHA256SUMS, restricted-PATH and relocation smoke. Global basename resolution and host System32 inventory do not prove every module loads on a clean target. |
| Licensing | S [R5] | No project-wide root LICENSE; HooHash MIT development basis recorded, historical GPL headers preserved; package distribution gate pending. Core/OpenLibm/BLAKE3/pool-derived material tracked separately. |
| Platform tests | R [R2,R6,R7] | WSL Ubuntu 24.04 Qt 6.4.2 offscreen, pinned Core/OpenLibm, 50/50 build targets and 35/35 CTest at historical `4f768af...`; later PR metadata reports 36/36 Windows UCRT64 and WSL. Earlier native Windows MSVC/CUDA RTX 3060 35/35 reported. These are distinct runs. |
| Stability | R/U [R6] | 120 s WSL localhost CPU run: 4,047,360 hashes, expected exit 130 and 16.2 ms stop latency. This is not a tree-containment or 24 h result. Exact completed long-soak artifacts were not retrieved. |
| Distribution artifacts | U | Private bundle bytes, exact final DLL inventory, runtime load traces, clean VMs, signatures, license clearance and bare-metal Linux GPU/desktop acceptance not available here. |

The key distinction is cooperative success on a responsive child versus kernel-enforced cleanup in failure cases. The observed adapter does not establish the latter. The presence of a CUDA device in WSL `nvidia-smi` is not a native Linux CUDA execution result; the cited WSL evidence explicitly reports unavailable `nvcc`.

## 3. Threat model and product invariants

Assets: user consent, workstation CPU/GPU availability, payout destination, local configuration, mining accounting integrity, network privacy, application/install integrity and verifiable source lineage. Trust boundaries: user/UI → supervisor → trusted miner CLI → GPU engine/oracle; pool → protocol parser; child output → GUI; package build → release storage → user's loader. Treat remote messages, persisted configuration, child diagnostics and downloaded archives as untrusted input. Same-user malware or administrator compromise is outside the guarantees of process containment; a Job Object is not a general security sandbox.

| Threat | Required defensive behavior |
|---|---|
| Unintended or hidden mining | Default idle/mock; deliberate Start per session; persistent visible status while hidden; no boot/login/background service/autorestart by default. No wallet seed or private key. |
| GUI/CLI crash, hanging child, descendant leak | Containment before executing miner work, bounded stop escalation, independently observed tree empty; prevent concurrent restart while cleanup unresolved. |
| Malicious pool / protocol abuse | Bound frame bytes, nesting, arrays, strings, job lifetime, difficulty/target conversions, retries, queued jobs and submissions; reject malformed/unsolicited messages; use authenticated TLS when supported, no silent downgrade. |
| Event spoofing / output flood | Strict typed/versioned event schema and session/sequence checks; never treat child text as a command, trusted UI action or authorization; rate-limited plain-text diagnostics. |
| Executable/config injection | Trusted packaged executable defaults; canonical absolute paths, typed arguments, no shell invocation; developer override explicit and visibly warned; do not let pool messages choose local paths. |
| Credential and privacy leakage | No secret storage by default; minimize child environment; strip credentials and local paths from logs/exports; opt-in export preview; no unsolicited telemetry upload. |
| Resource exhaustion | Finite parser queues, CPU/GPU selection and limits, backoff, bounded log/spool, free-space checks, cancellation, responsive UI. No overclock, fan or power manipulation. |
| Supply-chain compromise | Pinned dependency revisions, package hashes, release signature, verified publisher, immutable build records, SBOM and dependency vulnerability review. |
| Remote control / autostart | Out of scope for current Alpha; no listener, remote start, persistence or elevation. New capability requires separate owner decision and threat review. |

## 4. Process lifecycle architecture

### 4.1 Shared state contract (P)

Use `Idle → Starting → Running → Stopping → Idle` with explicit `Failed` and `CleanupUnconfirmed` states. Distinguish user consent, validated settings, containment establishment, executable startup, protocol authorization and active search. Every session has an ID, monotonic generation, immutable validated settings, ownership handles and a cancellation deadline. A fresh start is forbidden while a previous tree is not proven empty. The supervisor must not rely on a child-supplied event to assert cleanup.

Conceptual contract (not production code):

```text
start(settings):
  require explicit user action, Idle, previous containment empty
  validate settings and trusted executable/dependency paths
  acquire per-session containment and private IPC resources
  launch contained child; if any setup fails, terminate/reap and fail closed
  observe process startup; then protocol readiness
  report Running only at the appropriate confirmed stage

stop(reason):
  enter Stopping; prohibit new work/restarts
  issue cooperative cancellation and close work intake
  wait asynchronously up to grace deadline
  if descendants remain: terminate containment and wait bounded interval
  independently verify empty containment; reap direct child
  if empty: release handles and return Idle with recorded outcome
  else: CleanupUnconfirmed; keep Stop/diagnostics available; block restart
```

Suggested initial test thresholds, subject to Owner adjustment: 5 s cooperative grace, 5 s forced-cleanup observation, no surviving test process after successful stop. Do not interpret a timeout as cleanup success. A kernel/driver stuck in uninterruptible work can exceed a deadline; surface that state rather than claim an impossible unconditional bound.

### 4.2 Windows 10/11

Microsoft Job Objects group process lifetime and accounting [W1]. Configure an unnamed Job Object with `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`; the termination trigger is closure of the **last** handle, not simply closure of the GUI window. Do not permit breakaway or pass the Job handle to miner children. Use a restricted inheritance list for intended pipes only, RAII handles and explicit ownership. Verify nested job compatibility rather than assuming all existing host jobs allow a new assignment [W2].

**Preferred path (P):** native Windows launcher owned by GUI or a deliberately designed supervisor, using `STARTUPINFOEX`, `PROC_THREAD_ATTRIBUTE_JOB_LIST` and a configured Job Object during `CreateProcessW` [W3]. The API is documented for Windows 10 and later. Use a trusted application path, correctly encoded argv, explicit CWD and constrained environment; optionally create suspended, verify job membership and resume only on success. The job-list approach eliminates the separate creation-to-assignment interval for the intended child. Keep GUI ownership of the only long-lived Job handle (or prove a supervisor reliably closes it on GUI loss). Never silently run outside the job when setup fails. Return structured OS errors, including nested-job conflicts, without suggesting bypassing enterprise policy.

**Alternative (P):** `CREATE_SUSPENDED`, `AssignProcessToJobObject`, then `ResumeThread`; on assignment/resume error terminate and reap suspended child. This prevents normal child code before assignment but leaves a possible suspended orphan if the launcher dies between creation and assignment. Treat as non-equivalent until tested or separately mitigated; prefer atomic assignment on supported platforms. Do not use post-`QProcess::started` assignment: it is already too late to guarantee pre-execution containment. Qt's Windows creation-argument hook is not by itself proof that the process handle/thread lifecycle is controlled; use an explicitly supported native launcher or a tested adapter preserving pipe and wait semantics [W4].

For graceful stop, retain the existing stop-file contract initially. Monitor Job membership and process termination using reliable handles and job accounting; notifications can assist but do not replace verification. Forced stop uses `TerminateJobObject`, with final handle close as crash backstop. Test whether the CPU oracle and CUDA grandchild inherit the job. Test GUI death before, during and after launch, CLI death while GPU work runs, and accidental duplicate handle inheritance. Do not implement `taskkill /IM` or process-name scanning as the primary safety mechanism (can target unrelated processes).

### 4.3 Ubuntu 22.04/24.04

A dedicated process group/session makes normal `SIGTERM`/`SIGKILL` group shutdown possible [L1]. It cannot guarantee parent-death cleanup or prevent a descendant from creating another session. `PR_SET_PDEATHSIG` applies to the calling process; its parent-thread semantics, setup race and noninheritance across fork matter [L2]. A child should set its parent-death behavior before work and check expected parent identity after setup; do not treat PID checks alone as identity protection or descendant containment. Prefer a supervisor with an inherited liveness pipe; GUI crash or close causes EOF when no other writer is retained. A watchdog must stop on EOF, not restart work. Avoid unsafe post-fork C++/Qt operations in multithreaded programs; keep pre-exec steps minimal or implement a dedicated helper.

**Preferred (P):** transient per-session systemd user service with `KillMode=control-group`, bounded `TimeoutStopSec`, no restart policy, no enablement/linger requirement and a supervised foreground process [L3]. The service's main supervisor monitors GUI liveness and exits/stops on loss; systemd then cleans the whole cgroup. A transient unit alone does not automatically tie its lifetime to an unrelated GUI; prove that relationship. Ensure work does not start before the session is attached to its service/cgroup and handshake complete. Validate user manager availability and unit identity; if unavailable, fail closed for the stronger containment mode. A lower-assurance process-group/PDEATHSIG fallback may be considered for developer-only testing, clearly labeled and never automatically selected for production mining. No root, setuid, privilege escalation or system-wide persistent unit is needed for the desktop baseline.

Use Qt 6.4.2 compatibility on the observed WSL build: `QProcess` Unix process parameter APIs introduced after 6.4 cannot be assumed available. Select platform-native helpers at compile/runtime based on tested minimum versions. Verify behavior under both Ubuntu releases, X11/Wayland, absent user manager and constrained sessions. For hard hangs, report unresolved cgroup members and prohibit restart. For normal stop, wait for child reaping and cgroup emptiness, not just receipt of a signal.

## 5. Desktop integration

- **UI:** retain Qt Widgets and separate CLI. Maintain English/Traditional Chinese text; explicit Idle/Running/Stopping/Failed status and device/pool identity. Tray Hide is deliberate and clearly keeps work running; Exit means stop and cleanup. If no tray host exists, do not allow hiding the only control surface while mining. Do not infer Linux tray support from offscreen tests.
- **DPI/accessibility:** test 100%, 125%, 150%, 175%, 200%, mixed-monitor moves and scaling changes; keyboard operation, clipped translations, status visibility and accessible Stop. Qt device-independent geometry is not a substitute for actual desktop tests [D1].
- **Sleep/resume:** proposed conservative policy: stop on suspend notification when available; after resume reconcile process tree, invalidate old job/session state, require explicit Start. Handle missed suspend notifications and network changes without automatic mining restart. Distinguish OS shutdown, user logoff and ordinary window close. Never block system shutdown indefinitely.
- **Telemetry:** optional NVIDIA NVML read-only adapter [D2]. Use trusted driver library loading and bounded background polling; query available device identity, temperature, utilization, memory and power where supported. Map GPU identity with stable UUID/PCI information rather than assuming CUDA/NVML ordinal equality. Unsupported, missing driver, permission or stale sample = N/A with reason, not zero. Handle device disappearance and repeated errors without tight loops. On Linux, optional read-only hwmon/sysfs support [D3]; label source/units, discover by device identity, do not write power/thermal controls. No AMD mining acceptance implied by telemetry visibility. Unsupported CUDA selection must fail clearly, not silently switch to CPU.
- **Privacy:** no external telemetry by default; diagnostics are local and user-exported. Document what continues while hidden, what is collected, and what is not.

## 6. Defensive IPC, network and local configuration

Build on existing bounded reads and field allowlist; do not rewrite the protocol without evidence. The following are proposed tests and contracts, not confirmed vulnerabilities.

1. Typed JSONL schemas per event version; allow known event names, strict scalar types, finite numbers, bounded strings/arrays/depth, duplicate-key policy and monotonic per-session sequence. Never permit an arbitrary nested object via a nominally safe field. Separate supervisor-generated lifecycle events from child-originated observations. Guard late output from old generations and forged `process_lifecycle` messages. Treat a partial line at exit according to an explicit framing contract. Limit event count, total pending bytes, parse time and queued UI updates; Qt's own buffering and final drain loops also need stress evidence.
2. Validate Stratum frame limits **before** unbounded accumulation or expensive parsing. Check IDs/correlation, known methods, exact header and hex length, nonfinite/negative/overflow values, extranonce widths, target arithmetic, job generations and stale share handling. Rate-limit reconnect/backoff, submissions and malformed-message logging. Treat EOF, partial frames, fragmentation and disconnect as routine failures. Confirm CPU candidate full-digest recheck remains in place. Test on isolated loopback/fake peers; do not use real pools for adversarial testing. If a pool lacks TLS, label plaintext transport and its privacy/authenticity limits rather than claiming secure transport.
3. Keep typed argv and no shell; reject embedded NUL/control characters and ambiguous option values at both GUI and CLI. Canonicalize executable paths, reject unexpected file types and untrusted path redirection; default to exact package binaries. Treat browsing to arbitrary executables as developer-only or explicitly warned opt-in. Minimize inherited PATH, Qt plugin paths, loader and runtime injection variables; retain only required OS/environment variables. Do not persist payout credentials. The public payout address is not a private key but can be privacy-sensitive. Environment passing avoids normal command-line exposure, not same-user process inspection or crash dumps.
4. Redact structured fields before serialization, not solely literal text replacement. Strip credential aliases, endpoint userinfo, sensitive local paths, control sequences and unexpected nested values; test case/encoding variations and errors containing config content. Plain text display, no rich-text/command evaluation. Limit diagnostics per session and total retention across sessions; avoid accidental raw-child-output capture in support bundles. Keep private stop/IPC artifacts under user-controlled directories with restrictive permissions/ACL and safe cleanup; prefer inherited pipes where feasible.
5. No remote API, RPC listener, scheduled task, startup registry entry, automatic update or background persistence in this stage. If future remote management is approved, use a separately reviewed opt-in design, explicit authentication/authorization, local binding by default, auditability and revocation. Do not use mining software exclusions from antivirus as installation instructions.

## 7. Packaging and distribution architecture

### 7.1 Windows

Preserve the private portable layout (GUI root, `bin/` CPU/CUDA CLI, `cuda/` engine and oracle) until containment and clean-install work pass. Current script copies Qt/compiler/OpenSSL runtimes and three VC runtime files from local System32, records pacman ownership/license metadata for MSYS2 DLLs, and uses a manifest [R3,R4]. Current script states no CUDA Toolkit DLL is bundled and the installed NVIDIA driver supplies runtime driver components; confirm this against actual binaries and dynamic load traces. This is a script observation, not an independently verified final package inventory.

- Use exact selected compiler/Qt kits; keep MinGW and MSVC binary interfaces separate at the process boundary. Record UCRT64 package versions, Qt modules/plugins, OpenSSL version and ABI, CUDA compiler/toolkit and static/dynamic runtime link selection, driver minimum and architecture. Prefer official redistributable deployment or a documented approved app-local VC runtime source rather than copying arbitrary host files. No claim of permission for existing System32 copies.
- `windeployqt` is a starting point, not complete closure [W5]. Build a per-module PE import/delay-load graph plus runtime load trace. A DLL found elsewhere in the bundle is not necessarily visible to the requesting executable. Replace the global host System32-name exemption with a justified OS-provided allowlist verified on clean targets. Check plugin dependencies, identical-name conflicts, API-set resolution, OpenSSL providers if applicable, and NVIDIA dynamically loaded driver libraries. Use the installed driver, not a bundled arbitrary driver copy.
- Use secure DLL loading for runtime loads: absolute trusted paths or appropriate `LoadLibraryEx` search flags, `SetDefaultDllDirectories`/`AddDllDirectory` as required [W6]. These do not retroactively protect pre-main imports; secure install paths and minimal explicit child environments remain necessary. Avoid inherited PATH search and current-directory dependency lookup. Verify `qt.conf`/plugin path and environment injection behavior. Test malicious same-name DLL/plugin in CWD and inherited path using harmless sentinel fixtures only; pass means untrusted fixture never executes.
- Preserve portable usability under spaces, Unicode/Traditional Chinese, long paths and relocation. For installer later, prefer a standard non-elevated per-user installation where feasible; protect executable files from other users, never require administrator privileges to mine. Standard uninstall stops session and removes program files/optional user settings with consent. Avoid startup registration, scheduled tasks and hidden services. Installer format (MSI/MSIX/other) remains Owner decision; verify native Windows version and GPU support rather than assuming packaging format solves lifecycle.

### 7.2 Linux

Build/test native x86_64 CPU on Ubuntu 22.04 and 24.04; separately test native Linux CUDA with supported toolkit/compiler/driver and real GPU. First deliver internal tarball and/or `.deb` for explicit manual launch. Prefer distro Qt/OpenSSL dependencies when practical, with package-specific version constraints and notices. Build against the oldest supported distro baseline or separate distro-specific packages; validate glibc/libstdc++ symbol versions, ELF `DT_NEEDED`, RUNPATH, Qt QPA plugins and dynamic loads. Do not assume an Ubuntu 24.04 build works on 22.04. Avoid `ldd` on untrusted executables; use static inspection and trusted runtime tracing on test packages. Avoid writable or uncontrolled loader paths (`LD_LIBRARY_PATH`, `LD_PRELOAD`, Qt plugin paths); no blanket bundling of glibc or driver libraries. AppImage is optional after clean desktop, FUSE and license tests, not a shortcut to dependency or containment assurance.

### 7.3 Build and release integrity

Pin source commits, toolchain/package versions and cryptographic hashes; capture clean checkout, submodule/source inputs, build commands, CMake cache, dependency lock/inventory, linker maps, compiler flags, OS image and exact executable hashes. Build on clean workers with least privileges. Pin CI third-party actions to audited immutable revisions. Produce deterministic archives where feasible (sorted files, controlled timestamps, normalized paths); compare independent unsigned builds and document nondeterministic fields. Do not claim reproducible builds merely because checksums were recorded. Generate per-file SHA-256 and archive SHA-256, an SPDX or CycloneDX SBOM, license notices, signed provenance/manifest and platform signing when available. A checksum inside the same unsigned package is integrity checking, not publisher authentication. Protect signing keys, document verification and revocation. Scan archive extraction paths for traversal, absolute names, symlink/reparse escapes and unexpected files; test tamper rejection before executing package contents. No automatic download or update without a separate signed-update design.

## 8. Source provenance and license compliance

The algorithm's mathematical description and copyright in a specific source implementation are distinct. Do not infer that a public blockchain algorithm makes all miners, reference code, fixtures or optimized implementations MIT. Conversely, do not add a new blocker to local development contrary to the Owner's recorded decision.

Inspected `THIRD_PARTY_NOTICES.md` [R5] records:

| Component | Historical evidence in repository | Required exact-package work |
|---|---|---|
| HooHash / Core | Hoosat root license change at `9634f11410a2d71be21086e813263fa007fb6810`; pinned Core `bc08108ceccd957c79040dc7fedc1d56d8d47f97` has MIT HooHash headers citing transition; older upstream GPL-3.0-or-later headers retained in history | Preserve source pins, complete notices, headers, patches and historical transition. Review the distributed files, not just repository root license. Local development basis already accepted in project record. |
| BLAKE3 1.5.1 | Pin `54930c95227daaac4dcf1eb3028e2f4e0768d139`, CC0-1.0/Apache-2.0 upstream option; Core copies modified | Verify exact license option, preserve applicable texts/attribution and changes. |
| OpenLibm 0.8.7 | Pin `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`; mixed header notices, Debug/Release archive-member inventories | Include exact source-file notices and link-selected component records; root label not sufficient. |
| OpenSSL | Prior Debian 3.5.7 inventory and WSL 3.0.13 evidence; Windows script expects `libcrypto-4-x64.dll` | Identify actual version/build and governing terms for each target. OpenSSL 3.x uses Apache-2.0; check exact upstream package, transitive code and notices. |
| Pool-derived candidate/test data | Pinned candidate described as unlicensed and not compiled into cited Linux binaries | Keep out of distributions pending permission or replace with independent fixtures; verify source archive excludes it too. |
| Qt and plugins | Qt Widgets chosen, Windows UCRT64/WSL Qt variants differ | Check module-specific LGPL/GPL/commercial terms, dynamic/static linking and source/relink/notice obligations [C1]. Do not equate dynamic linking alone with compliance. |
| MinGW/GCC/MSVC/UCRT | Runtime files and pacman metadata collected; VC files copied from local System32 | Identify exact package, applicable runtime exceptions or redistributable terms, notices and approved acquisition/deployment. |
| CUDA/NVML | Toolkit/compiler and driver-dependent components; script says toolkit DLLs not bundled | Check actual static-linked and bundled SDK components against version-specific CUDA EULA redistributable list and conditions [C2]. Distinguish installed driver requirement from redistributed SDK component. |
| Project source | No root LICENSE in inspected notice record | Owner must decide intended project license and ensure compatible rights before public source or binary distribution. Do not add LICENSE automatically. |

For every package: map each file and each linked/static component to origin URL, immutable version, source hash, build/patch provenance, binary hash, SPDX expression or manual-review label, license texts, copyright/attribution, source/relink obligations, redistribution status and reviewer/date. Include required-but-not-bundled dependencies separately. Unknown = pending, never assumed permitted. The source repository's public visibility is not itself a license grant. This document makes no legal conclusion about historical relicensing authority, compatibility, or third-party distribution rights. Preserve existing technical and licensing gate separation.

## 9. Proposed validation matrix

All rows below are **P / NOT RUN by this report**. Existing recorded test successes in section 2 are not a substitution. Store exact SHA, package hash, OS build, toolchain, GPU/driver, command, sanitized logs, process identity and timestamps, expected/actual result and reviewer. Test isolated local fixtures only unless separate authorization allows live pool work.

| ID | Test | Required evidence / proposed pass condition |
|---|---|---|
| LIFE-01 | CPU/CUDA normal Stop and Exit; Hide/Show | Cooperative stop outcome; no remaining child or descendants after Exit; Hide behavior explicit and visible. |
| LIFE-02 | GUI hard termination during active CPU/CUDA and oracle child | Independently enumerate containment; no surviving miner work or test child; no automatic restart. |
| LIFE-03 | Kill GUI at each startup boundary; forced containment setup/assignment failure | No runnable uncontained miner, no orphan (including suspended child), clear error, safe retry only after cleanup. |
| LIFE-04 | CLI crash with active CUDA grandchild; ignore stop file; failed stop-file write | Escalation deadline observed, descendants terminated or CleanupUnconfirmed, no new session while unresolved. |
| LIFE-05 | Nested Windows Job, restricted assignment, duplicated handles, handle inheritance | Membership established or fail closed; no unexpected handle keeps job alive. |
| LIFE-06 | Linux user manager absent, parent death, fork/grandchild and new-session fixture | cgroup containment verified or startup rejected; group-only mode not falsely labeled equivalent. |
| LIFE-07 | Repeated Start/Stop, fast restart, old-generation events, PID reuse simulation | No stale event updates active session, no cross-session termination, no resource leak. |
| LIFE-08 | Suspend/resume, logout, shutdown, network loss | Stop/reconcile as defined; no unattended restart; UI stays truthful. |
| SEC-01 | Malformed/oversized/deep JSONL, flooding stdout and stderr, forged lifecycle events | No crash/hang, bounded memory/disk/queue/CPU; no unauthorized state transition. |
| SEC-02 | Malformed Stratum frames, invalid lengths/targets/IDs, reconnect storm, delayed responses | Bounds and state fences enforced; no unintended submissions; responsive Stop. |
| SEC-03 | CLI/config path/argv and environment edge cases | No shell interpretation, no unauthorized executable or untrusted library loads. |
| SEC-04 | Redaction, export and crash/error diagnostics | No test secrets or forbidden paths in logs, settings or exports. |
| PKG-01 | Fresh Win10 supported build and Win11 VM, no dev toolkit, CPU only | Install/extract and run help/mock/CPU loopback; no missing dependencies or elevation. |
| PKG-02 | Native Win11 NVIDIA GPU with driver only; unsupported/missing GPU | CUDA KAT and bounded loopback on supported GPU; unsupported error/N/A without silent fallback. |
| PKG-03 | Native Ubuntu 22.04/24.04 X11/Wayland, CPU and separately real CUDA | Clean dependency install, actual GUI/tray and loopback; independent GPU proof where claimed. |
| PKG-04 | Spaces, Unicode, long paths, relocation, uninstall and reinstall | No loader/path failure or unexpected persistent processes/files; explicit settings retention policy. |
| PKG-05 | Untrusted CWD/PATH/plugin sentinel, modified package, manifest traversal | Sentinel never loads; tampered package rejected before execution; no out-of-root access. |
| UI-01 | English/zh-TW, DPI 100–200%, mixed displays, no tray host | Start/Stop visible, no clipped essential controls, no hidden inaccessible mining. |
| UI-02 | NVML/hwmon absent, permission denied, device changed, polling failure | N/A or stale indicator, no write operation, no UI freeze or fake zero. |
| SOAK-01 | 24 h isolated loopback per supported backend/platform | Bounded RSS, handles, queue, logs and disk; sustained responsiveness; independent final tree cleanup. Record drift and maximums; no invented universal acceptable slope. |
| REL-01 | Exact final archive, SBOM, notices, independent build and signature verification | Every file/component accounted for; all public-distribution pending items resolved and Owner approves exact hashes. |

Suggested sequencing: run fast mock lifecycle fault injection first, then bounded CPU loopback, then physical CUDA cases, then clean platforms/long soak. Existing performance metrics remain descriptive; no hashrate gate introduced here. Report test status separately as PASS / FAIL / NOT RUN / BLOCKED, with reason. CI/headless or WSL evidence cannot substitute for actual desktop/driver behavior.

## 10. Prioritized implementation backlog for Codex

| Priority | Work package | Completion criterion |
|---|---|---|
| P0-A | Audit all spawn sites (GUI CLI, CUDA engine, CPU oracle, test helpers); document actual tree and owners | Exact-head diagram and source references; identify every descendant path and escape risk. |
| P0-B | Implement Windows containment abstraction; prefer job-list creation | Fail-closed fault-injection tests LIFE-01–05, handle leak checks; no new live pool use. |
| P0-C | Linux supervised session containment and GUI liveness | LIFE-01–04,06; separate WSL evidence from native Linux acceptance. |
| P0-D | Unified lifecycle/cleanup state and asynchronous escalation | No false Idle while descendants remain; stale-session fence; visible error. |
| P1-A | Strict event/protocol bounds and diagnostics review | SEC-01–04, bounded queues and sanitized export; preserve existing compatibility where safe. |
| P1-B | Sleep/resume/tray/telemetry integration | LIFE-08 and UI-01–02 on physical desktops. |
| P1-C | Exact package dependency closure and clean-VM tests | PKG-01–05; replace ad-hoc runtime sourcing; signed manifest design. |
| P2-A | Platform soak and reproducible build evidence | SOAK-01; independent build comparison and explicit limitations. |
| P2-B | Exact-package notices, SBOM, release decision | REL-01; no publication until explicit authorization. |

Work in small reviewable PRs. Do not merge #61, modify formal gates, publish binaries, change project license or contact real pools merely because this report recommends future work. Keep correctness and verified candidate parity regressions intact. Prefer independent fake process fixtures that record child identity and simulate hangs, crashes and descendant creation; avoid testing against unrelated processes. Use native OS resources only when actually available; mark hardware-dependent rows blocked instead of emulating a PASS.

## 11. Owner decisions and release checklist

Proposed defaults not yet formally approved: Windows atomic job-list launcher; Linux per-session systemd user service; no production group-only fallback; stop-on-suspend with explicit restart; 5 s grace plus 5 s cleanup observation; portable internal bundle before installer; no autostart/remote control. Owner should confirm support scope (Windows 10 build and lifecycle policy, Ubuntu versions, GPU vendors), permission to browse external executable paths, tray continuation wording and distribution format/license. These choices do not alter existing acceptance gates.

- [ ] Exact source HEAD and relevant review threads checked; existing technical gates unchanged unless separately approved.
- [ ] Windows and Linux process-tree tests pass for each supported product configuration.
- [ ] Fail-closed startup, crash cleanup, resource bounds, consent, privacy and no auto-start independently verified.
- [ ] Native desktop/GPU/clean-machine evidence and soak results attached, with unsupported configurations labeled.
- [ ] Exact package manifest, dependency closure, SBOM, notices, source obligations, runtime redistribution and project licensing reviewed.
- [ ] Signatures/provenance and independent verification documented; hashes fixed for approval.
- [ ] Owner explicitly authorizes a defined artifact/channel. No private Owner bundle is promoted implicitly.

## 12. References and audit trail

Repository links below point to the pinned PR HEAD inspected for this reconstruction except where noted. Primary API references were consulted for key platform behavior; unverified/version-specific documentation must be rechecked against the exact selected SDK before implementation. Some secondary supporting URLs are pointers for follow-up rather than sources freshly opened in this reconstruction.

- [R1: GUI adapter implementation](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/gui/live_cli_backend.cpp) and [header](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/gui/live_cli_backend.h) — inspected.
- [R2: GUI architecture decision](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/docs/GUI_ALPHA_DECISION.md) — inspected.
- [R3: Private bundle generator](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/tools/windows/New-OwnerDesktopAlphaBundle.ps1) — targeted inspection.
- [R4: Bundle smoke/verification script](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/tools/windows/Test-OwnerDesktopAlphaBundle.ps1) — targeted inspection.
- [R5: Third-party notices](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/THIRD_PARTY_NOTICES.md) — inspected; upstream pins reported by this source, not independently re-audited.
- [R6: WSL evidence](https://github.com/edisontw/pepepow-miner/blob/5ec451290fb8f48c896108a39a879acc47201d74/docs/VALIDATION_EVIDENCE/G4/desktop-alpha-v013-linux-wsl-2026-11-30.md) — inspected.
- [R7: PR #61](https://github.com/edisontw/pepepow-miner/pull/61) — previous-session metadata and current changed-file list, not new test execution.
- [W1: Microsoft Job Objects](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects) — consulted.
- [W2: AssignProcessToJobObject](https://learn.microsoft.com/en-us/windows/win32/api/jobapi2/nf-jobapi2-assignprocesstojobobject) — consulted; see also [Nested Jobs](https://learn.microsoft.com/en-us/windows/win32/procthread/nested-jobs).
- [W3: UpdateProcThreadAttribute / JOB_LIST](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-updateprocthreadattribute) — consulted; see also [process creation flags](https://learn.microsoft.com/en-us/windows/win32/procthread/process-creation-flags).
- [W4: Qt QProcess](https://doc.qt.io/qt-6/qprocess.html) — consulted; version-specific API availability must be checked.
- [W5: Qt Windows deployment](https://doc.qt.io/qt-6/windows-deployment.html) — consulted.
- [W6: Microsoft dynamic-link library security](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-security) — consulted; [SetDefaultDllDirectories](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-setdefaultdlldirectories).
- [L1: Linux setpgid(2)](https://man7.org/linux/man-pages/man2/setpgid.2.html) — reference pointer.
- [L2: Linux PR_SET_PDEATHSIG](https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html) — consulted.
- [L3: Ubuntu Jammy systemd.kill](https://manpages.ubuntu.com/manpages/jammy/man5/systemd.kill.5.html) and [systemd.kill upstream](https://www.freedesktop.org/software/systemd/man/256/systemd.kill.html) — search results consulted; latest upstream page returned access error.
- [D1: Qt high DPI](https://doc.qt.io/qt-6/highdpi.html) — reference pointer.
- [D2: NVIDIA NVML reference](https://docs.nvidia.com/deploy/nvml-api/latest/nvml-api-reference.html) — previous research search result; direct fetch in reconstruction failed, verify exact version/device API before implementation.
- [D3: Linux AMDGPU thermal/hwmon documentation](https://docs.kernel.org/6.5/gpu/amdgpu/thermal.html) — reference pointer.
- [C1: Qt GPL/LGPL obligations](https://www.qt.io/development/open-source-lgpl-obligations) — consulted.
- [C2: CUDA Toolkit EULA](https://docs.nvidia.com/cuda/eula/) — consulted; use actual toolkit-version terms for package decisions.
- [OpenSSL license](https://www.openssl-library.org/source/license/) — reference pointer.
- [SPDX](https://spdx.dev/) and [CycloneDX](https://cyclonedx.org/) — proposed SBOM standards, exact version to select during implementation.

**Final disposition:** proceed with local defensive engineering and evidence collection. Public distribution remains pending. Recheck current main/PR state and exact package contents before acting on this report. No claim is made that this replacement reproduces the inaccessible original research verbatim.
