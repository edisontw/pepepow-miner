# Desktop Alpha architecture decision

Date: 2026-11-29 (Asia/Taipei)
Status: **Qt 6 is selected; the Desktop Alpha has a default mock backend, explicit CLI-process adapter, and a native system-tray menu. Packaging and distribution clearance remain open.** This decision does not mark G2 accepted or authorize a binary release.

## v0.1.4 persistent CUDA GUI integration candidate

Against main `1c4cd84ba4b7b709c1c3a6448e19b72d88d515d2`, the current Desktop Alpha candidate adds a manual CUDA engine-mode selector. One-shot is selected by default; persistent is labeled experimental and is passed explicitly to the existing CLI. The GUI surfaces the selected engine and persistent matrix-cache hit/miss diagnostic while keeping full-digest CPU verification in the CLI. English and Traditional Chinese labels are included. Windows UCRT64 GUI regressions passed 30/30 on the candidate branch, including GPU-free fake-CLI Start/Stop checks for both UI languages. This implementation does not change ADR-0001's Proposed status or pass G2/G4.

## Decision

Build the Desktop Alpha as a Qt Widgets application in C++, with the GUI as a separate optional CMake target. Keep the mining implementation in the existing CLI. `LiveCliBackend` owns a `QProcess`, consumes the CLI's JSONL event stream through an allowlist, passes the public payout login only in the child process environment, and requests cooperative shutdown through a private temporary stop-file path. On Windows, the backend owns a kill-on-close Job Object for the CLI process tree. It closes that job when the CLI exits, so surviving descendants are cleaned up even while the GUI remains open; abrupt GUI exit also closes the handle. If containment cannot be established, the backend fails before launching the CLI. The UI defaults to a clearly labeled mock simulation; the user must select the CLI backend and explicitly press Start before any miner process is launched.

Qt is the better first fit for this repository because the host and CLI are C++/CMake, and Qt's `QProcess` directly exposes child-process lifecycle and standard input/output/error. Qt 6.12 documents Windows 10 version 1809 and Windows 11 support, as well as Ubuntu 22.04 and 24.04 configurations; 6.12 is also the last Qt release line supporting Windows 10. The Windows Alpha build was tested with the MSYS2 UCRT64 Qt 6.12 package. A Qt 6.4.2 GUI/CLI build also passed under WSL Ubuntu 24.04, but that is not bare-metal Linux or Linux tray-host acceptance.

Tauri 2 remains the fallback if Qt's exact package licensing or clean-install requirements fail the G2-00 spike. Tauri's Windows and Linux prerequisites add WebView2 and WebKitGTK platform dependencies and introduce a Rust plus web-frontend stack. Its sidecar support can manage the existing CLI as a child process, so it does not require an in-process C++ ABI. Tauri's core is MIT or Apache-2.0; frontend and bundled component licenses still need review. It is viable, but it adds another application stack beside the current C++/CMake CLI.

## Licensing and packaging boundary

This is a development-framework choice, not a redistribution clearance. Qt modules have module-specific license terms; an LGPL build can require notices, source access, and a relinking path. Before producing or distributing an installer, record the exact Qt version, modules, compiler/runtime, dynamic-link configuration, license texts, notices, and package inventory under the separate Distribution License Compliance gate. Qt's `windeployqt` collects Qt runtime libraries and plugins on Windows, but packaging and an installed-machine test are still pending. A local throwaway deployment needed explicit MSYS2 compiler-runtime and transitive DLL collection; its 44 files total 81.43 MiB. This is an initial development package, not a minimized release package or clean-machine installation result.

## Alpha boundary

- The GUI and miner remain separate processes and components. The GUI does not reimplement HooHash, Stratum, target calculation, or candidate verification.
- The mock backend labels every event as simulated and makes no network connection. Mock accepted/rejected events are not mining evidence.
- The CLI backend selects the CPU miner or CUDA product and accepts explicit mode, endpoint, public payout address, worker limits, response/runtime limits, submit interval, and CUDA engine/CPU oracle paths. It does not request private keys or seed phrases. CUDA full-digest CPU recheck remains in the CLI.
- English and Traditional Chinese UI text is available from a local language selector. A language change is saved locally and applied after restarting the application.
- The system tray offers Show, Hide, Stop, and Exit actions when the desktop provides a tray host. Hiding keeps the selected session running and the tooltip explains that behavior. Stop and Exit use the active session and cooperative CLI stop-file path; Exit waits for the child to stop before closing.
- A GUI crash must not silently restart mining, and startup must never start a miner automatically.
- The payout login is excluded from saved settings and must be entered for each live session; older saved payout values are deleted at startup. Credentials must never enter settings, logs, or support bundles. JSONL diagnostics are sanitized before display or export.
- Sleep/resume, bare-metal Linux tray-host behavior, disconnect recovery, clean installation, and 24-hour platform observation remain unimplemented acceptance work.

## Reproducible prototype check

The first mock prototype was built on native Windows 11 Pro x64 (build 26300) with MSYS2 UCRT64 GCC 16.2.0, CMake 4.5.1, and Qt 6.12.0. The `desktop_alpha_mock_smoke` CTest passed (1/1), exercising a simulated complete session, accepted/rejected event rendering, a second-session user stop, and payout-field exclusion from JSONL. A throwaway deployed copy also passed `--self-test-mock` with `PATH` restricted to Windows system directories; the deployed window rendered the full simulated event sequence. At that prototype stage, Linux had not been verified because Ubuntu 24.04 WSL was unavailable; later WSL evidence is recorded below.

Example configuration with Qt available:

```powershell
$env:QT_PREFIX = "D:/path/to/Qt/6.12.0/<kit>"
$env:PATH = "$env:QT_PREFIX/bin;$env:PATH"
cmake -S . -B build/desktop-alpha -DHARNESS_CONTRACT_TESTS_ONLY=ON `
  -DPEPEPOW_ENABLE_DESKTOP_ALPHA=ON -DBUILD_TESTING=ON `
  "-DCMAKE_PREFIX_PATH=$env:QT_PREFIX"
cmake --build build/desktop-alpha --target pepepow-desktop-alpha
ctest --test-dir build/desktop-alpha -R desktop_alpha_mock_smoke --output-on-failure
& build/desktop-alpha/gui/pepepow-desktop-alpha.exe
```

Run the GUI from a shell whose `PATH` includes the selected Qt kit's `bin` directory, or run the packaged deployment produced by the later packaging spike. The prototype executable is dynamically linked and is not a standalone Windows binary.

The English and Traditional Chinese mock smoke tests exercise simulated completion and stop. The CLI process smoke test launches a local fake executable, checks argument/environment handoff and JSONL redaction, and verifies stop-file cooperation; it is process-adapter coverage, not mining evidence. When configured with the actual live CPU target, `desktop_alpha_live_cli_loopback` launches that CLI against a local loopback Stratum fixture, verifies Subscribe/Authorize status, and stops through the same stop-file path. Neither test contacts a public pool or establishes physical-GPU acceptance.

The synthetic harness option only avoids requiring the pinned hash reference for the two GUI-only smoke tests. It is not a substitute for the repository's actual HooHash or miner tests.

On 2026-12-01, the Windows process-containment candidate was built on Windows 11 x64 with MSYS2 UCRT64 GCC 16.2.0, CMake 4.5.1, and Qt 6.12.0. The focused CLI and process-lifecycle CTest selection passed 11/11, and the CLI-exit/grandchild cleanup test passed 20 consecutive runs. Coverage includes forced GUI termination, CLI-exit cleanup, nested Job Objects, fail-closed creation/attribute fault injection, and three cooperative Start/Stop sessions in one GUI process. A separate Release build with the process fault-injection option disabled also compiled both GUI and fake-CLI targets. These are local native test results; repository CI and formal acceptance remain separate evidence.

## Integrated CLI and tray checks (2026-11-29)

The current Windows native build passed five Desktop Alpha tests, including English and Traditional Chinese tray menus and a fake-process tray Stop that verifies cooperative shutdown. A non-offscreen Windows self-test found a native tray host and registered the tray icon. Separate CPU and RTX 3060 GUI-to-CLI loopbacks passed against `127.0.0.1`; the CUDA candidate's full 32-byte digest matched both the CLI CPU recheck and an independent pinned-Core oracle. This verifies the Windows GUI-to-CUDA process path, not a public-pool share or CUDA vendor-toolchain qualification.

The WSL Ubuntu 24.04.4 Qt 6.4.2 GUI/CLI build and five offscreen tests passed. Those tests verify menu actions and localization only; WSL/offscreen does not establish that a Linux desktop exposes or displays a native tray host. The initial Windows Owner real POOL/SOLO CLI results are recorded separately. The v0.1.3 private Windows bundle now has relocation and restricted-PATH smoke evidence, while formal G1 acceptance, bare-metal Linux GUI, sleep/resume, and Distribution License Compliance remain open.

## Desktop Alpha v0.1.3 WSL Linux validation (2026-11-30)

The v0.1.3 branch head `4f768af081e03da03ce031b1865faa771fd763f4` built the pinned-Core CPU CLI, CUDA process wrapper, and Qt GUI in Ubuntu 24.04.4 LTS under WSL2. The environment used Linux 6.18.58.1, GCC/G++ 13.3.0, CMake 3.28.3, Ninja 1.11.1, Qt 6.4.2, OpenSSL 3.0.13, and Python 3.12.3. The pinned PePe-core and OpenLibm v0.8.7 builds were used. All 50 build targets succeeded and the full CTest suite passed 35/35 in 8.20 seconds.

A 120-second CPU localhost-only high-difficulty Stratum session completed 4,047,360 hashes across 7,905 search samples, with zero accepted, rejected, stale, invalid, or pool-error events. The measured active rate was 35,458.8 H/s and the whole-session rate was 33,710.6 H/s (95.1% whole/active); cooperative stop completed in about 16 ms. The [WSL evidence record](VALIDATION_EVIDENCE/G4/desktop-alpha-v013-linux-wsl-2026-11-30.md) contains build details, timing percentiles, and limitations.

This is Linux-userland build and loopback evidence under WSL2. Qt tests ran with the offscreen platform; no bare-metal Linux desktop or tray host was tested. WSL exposed the RTX 3060 to `nvidia-smi`, but `nvcc` was not installed, so no Linux CUDA kernel/device acceptance is claimed. The result does not complete G1 or G4 and does not explain the historical live-pool rate gap.

## Desktop Alpha v0.1.3 continuous-session diagnostics

The GUI process adapter records spawn, runtime, cooperative-stop, teardown,
exit-code, and exit-status fields. It continues to pass the payout login only
through the miner child's environment. CLI stdout/stderr are drained in bounded
8 KiB reads and 64 KiB turns; a JSONL line above 64 KiB or diagnostic line above
16 KiB is discarded with a localized notice. The visible event log retains at
most 1,000 blocks. Export uses a safe-field allowlist, removes payout/login and
local executable paths, suppresses oversized records, and rotates its temporary
JSONL spool at a 4 MiB cap. The mock smoke test exercises oversized output,
redaction, rotation, suppression, and process cleanup.

The dashboard distinguishes active CPU/kernel rate, whole-session rate, and
difficulty-weighted accepted work. It displays N/A if active-search timing is
unavailable. The associated [v0.1.3 Windows profile](VALIDATION_EVIDENCE/G4/desktop-alpha-v013-loopback-profiling-windows-2026-11-30.md)
uses only a deterministic localhost Stratum peer; it does not establish G1/G2/G4
acceptance. The private Owner package remains subject to exact-package
Distribution License Compliance and is not a public release.

## Primary references

- [Qt 6.12 supported platforms](https://doc.qt.io/qt-6/supported-platforms.html)
- [Qt 6.12 Windows 10 support plan](https://www.qt.io/blog/windows-10-eol-plans-in-qt)
- [Qt `QProcess`](https://doc.qt.io/qt-6/qprocess.html)
- [Qt LGPL obligations](https://www.qt.io/development/open-source-lgpl-obligations)
- [Qt Windows deployment](https://doc.qt.io/qt-6.10/windows-deployment.html)
- [Tauri 2 prerequisites](https://v2.tauri.app/start/prerequisites/)
- [Tauri 2 WebView versions](https://v2.tauri.app/reference/webview-versions/)
- [Tauri sidecar processes](https://v2.tauri.app/develop/sidecar/)
- [Tauri core license](https://github.com/tauri-apps/tauri/blob/dev/ARCHITECTURE.md#license)
