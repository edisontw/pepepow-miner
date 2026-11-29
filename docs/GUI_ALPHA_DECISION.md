# Desktop Alpha architecture decision

Date: 2026-11-29 (Asia/Taipei)
Status: **Qt 6 is selected; the Desktop Alpha now has both the default mock backend and an explicit CLI-process adapter. Packaging and distribution clearance remain open.** This decision does not mark G2 accepted or authorize a binary release.

## Decision

Build the Desktop Alpha as a Qt Widgets application in C++, with the GUI as a separate optional CMake target. Keep the mining implementation in the existing CLI. `LiveCliBackend` owns a `QProcess`, consumes the CLI's JSONL event stream through an allowlist, passes the public payout login only in the child process environment, and requests cooperative shutdown through a private temporary stop-file path. The UI defaults to a clearly labeled mock simulation; the user must select the CLI backend and explicitly press Start before any miner process is launched.

Qt is the better first fit for this repository because the host and CLI are C++/CMake, and Qt's `QProcess` directly exposes child-process lifecycle and standard input/output/error. Qt 6.12 documents Windows 10 version 1809 and Windows 11 support, as well as Ubuntu 22.04 and 24.04 configurations; 6.12 is also the last Qt release line supporting Windows 10. The Windows Alpha build was tested with the MSYS2 UCRT64 Qt 6.12 package. No native Linux Qt build has yet been run in this worktree.

Tauri 2 remains the fallback if Qt's exact package licensing or clean-install requirements fail the G2-00 spike. Tauri's Windows and Linux prerequisites add WebView2 and WebKitGTK platform dependencies and introduce a Rust plus web-frontend stack. Its sidecar support can manage the existing CLI as a child process, so it does not require an in-process C++ ABI. Tauri's core is MIT or Apache-2.0; frontend and bundled component licenses still need review. It is viable, but it adds another application stack beside the current C++/CMake CLI.

## Licensing and packaging boundary

This is a development-framework choice, not a redistribution clearance. Qt modules have module-specific license terms; an LGPL build can require notices, source access, and a relinking path. Before producing or distributing an installer, record the exact Qt version, modules, compiler/runtime, dynamic-link configuration, license texts, notices, and package inventory under the separate Distribution License Compliance gate. Qt's `windeployqt` collects Qt runtime libraries and plugins on Windows, but packaging and an installed-machine test are still pending. A local throwaway deployment needed explicit MSYS2 compiler-runtime and transitive DLL collection; its 44 files total 81.43 MiB. This is an initial development package, not a minimized release package or clean-machine installation result.

## Alpha boundary

- The GUI and miner remain separate processes and components. The GUI does not reimplement HooHash, Stratum, target calculation, or candidate verification.
- The mock backend labels every event as simulated and makes no network connection. Mock accepted/rejected events are not mining evidence.
- The CLI backend selects the CPU miner or CUDA product and accepts explicit mode, endpoint, public payout address, worker limits, response/runtime limits, submit interval, and CUDA engine/CPU oracle paths. It does not request private keys or seed phrases. CUDA full-digest CPU recheck remains in the CLI.
- English and Traditional Chinese UI text is available from a local language selector. A language change is saved locally and applied after restarting the application.
- Stop will use the CLI cooperative stop-file control. A GUI crash must not silently restart mining, and startup must never start a miner automatically.
- JSONL diagnostics are sanitized before display or export. Credentials must never enter settings, logs, or support bundles.
- Sleep/resume, tray behavior, disconnect recovery, clean installation, and 24-hour platform observation remain unimplemented acceptance work.

## Reproducible prototype check

The first mock prototype was built on native Windows 11 Pro x64 (build 26300) with MSYS2 UCRT64 GCC 16.2.0, CMake 4.5.1, and Qt 6.12.0. The `desktop_alpha_mock_smoke` CTest passed (1/1), exercising a simulated complete session, accepted/rejected event rendering, a second-session user stop, and payout-field exclusion from JSONL. A throwaway deployed copy also passed `--self-test-mock` with `PATH` restricted to Windows system directories; the deployed window rendered the full simulated event sequence. The Linux build has not been verified because the Ubuntu 24.04 WSL distribution was unavailable in this environment.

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
