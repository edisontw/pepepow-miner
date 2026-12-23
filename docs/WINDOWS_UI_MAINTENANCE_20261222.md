# Windows desktop maintenance and private review

## Scope and sequence

This round starts from `main` at `3dd7945840ee626a9cbde11051eef9e60e925937` in the canonical Edison checkout. The local maintenance branch is `codex/windows-ui-maintenance-20261222`. The three pre-existing documentation changes remain outside this work. No worktree, remote branch, deployment, transfer, or formal gate change is part of this round.

| Phase | Deliverable | Result |
| --- | --- | --- |
| A | Compare the historical desktop record, current UI, and available private-candidate receipts. Exercise Windows UI controls with isolated settings and local fixtures. | Completed for the source GUI. Candidate runtime differences are recorded below. |
| B | Correct the reproducible startup error message and add bilingual regression coverage. Verify repeated clicks, stop, exit, and settings. | Passed the focused source GUI checks below. |
| C | Reconcile the exact staged candidate and list the remaining clean-install and distribution evidence. | Manifest identities matched the receipts. Clean Windows validation is blocked and distribution remains on HOLD. |

## A and B — Desktop behavior

The historical [desktop guide](GUI_ALPHA_DECISION.md) describes the v0.1.3 flows and the v0.1.4 candidate. The current header still says `Desktop Alpha v0.1.3`, while the [bundle builder](../tools/windows/New-OwnerDesktopAlphaBundle.ps1) defaults to `0.1.4`. The selected CLI or mock is shown in the banner and the selected device appears in the status panel. Neither proves the identity of a running executable. Version and selection labeling remain a follow-up after the startup fix.

The Windows failed-start fixture reproduced a specific issue in both languages. When an existing invalid executable could not start, the GUI replaced the useful start error with a generic exit code. The fix retains the sanitized startup diagnostic, restores the controls, and shows the failed connection state. A missing executable still receives its existing guidance. The test uses a deliberately invalid local file and never launches a miner.

The mock now also clicks Start twice while active and Stop twice. The existing session and event assertions confirm that the extra clicks do not create another session. Fake CLI tests cover cooperative exit and repeated start and stop. Settings tests use a temporary settings directory and check persistence and payout opt-in removal.

## Windows validation

The host was `DESKTOP-PNBFBQE`, Windows build `26300.10251`. The existing UCRT64 tools under `D:\Dev\msys64\ucrt64` reported CMake 4.5.1, Ninja 1.13.2, GCC 16.2.0 and Qt 6.12.0. The GUI and fake CLI were built under `build/windows-ui-maintenance-20261222` with the synthetic-only CMake configuration. No miner target was built or run.

| Check | Result |
| --- | --- |
| Baseline focused mock, tray, settings, fake CLI exit, failure and repeated-session checks | PASS, 12/12 |
| New failed-start regression before the fix | FAIL, 2/2 languages reproduced the generic exit message |
| Focused Windows Qt offscreen regression after the fix | PASS, 24/24 including ten layout cases at 100–200% scale |
| Native Windows Qt platform with software rendering requested | PASS, 6/6 for failed start, mock and layout in both languages |

The native checks exercised the source GUI entry point with local self-test switches. The offscreen checks used the same executable and the existing CTest runner. No real miner, pool connection, GPU workload, or telemetry process was started. GPU utilization was not measured. Interactive visual acceptance and a clean Windows installation remain unverified.

The build and focused test commands used a process-local PATH and temporary directory. The following commands reproduce the build and the final offscreen selection from the repository root.

```powershell
$toolBin = 'D:\Dev\msys64\ucrt64\bin'
$env:Path = "$toolBin;$env:Path"
$buildPath = 'D:\Dev\pepepow-miner\build\windows-ui-maintenance-20261222'
New-Item -ItemType Directory -Path "$buildPath\tmp" -Force | Out-Null
$env:TEMP = "$buildPath\tmp"
$env:TMP = "$buildPath\tmp"
& "$toolBin\cmake.exe" -S . -B $buildPath -G Ninja -DCMAKE_BUILD_TYPE=Debug `
  -DHARNESS_CONTRACT_TESTS_ONLY=ON -DPEPEPOW_ENABLE_DESKTOP_ALPHA=ON -DBUILD_TESTING=ON `
  '-DCMAKE_PREFIX_PATH=D:/Dev/msys64/ucrt64' "-DCMAKE_C_COMPILER=$toolBin\gcc.exe" `
  "-DCMAKE_CXX_COMPILER=$toolBin\g++.exe" "-DCMAKE_MAKE_PROGRAM=$toolBin\ninja.exe"
& "$toolBin\cmake.exe" --build $buildPath --target pepepow-desktop-alpha desktop-alpha-fake-cli --parallel 2
& "$toolBin\ctest.exe" --test-dir $buildPath --output-on-failure -R '^desktop_alpha_(mock(_traditional_chinese)?|tray(_traditional_chinese)?|settings_persistence|layout_.*|cli_(process|exit|reconnect(_traditional_chinese)?|search_failure_status(_traditional_chinese)?|start_failure(_traditional_chinese)?|repeated_start_stop))(_smoke)?$'
```

The native checks invoked `pepepow-desktop-alpha.exe` with `--self-test-cli-start-failure`, `--self-test-mock`, and `--self-test-layout`, each with `--self-test-en` and `--self-test-zh`. The process-local settings were `QT_QPA_PLATFORM=windows`, `QT_OPENGL=software`, and `QT_QUICK_BACKEND=software`.

## C — Exact private candidate

The staged candidate is under `D:\Dev\_project-consolidation-backups\20261220-miner-v014-msys2-sources\closure-evidence-20261220\private-review-stage\candidate`. Its files and the original manifest were left unchanged. The receipt reports 194 staged entries, 140 original entries and zero integrity errors. This round rechecked the manifest identities and two file hashes without revalidating all 194 entries.

| Item | SHA-256 or result |
| --- | --- |
| `PRIVATE-REVIEW-SHA256SUMS.txt` | `8c2650de6d2396d12e8f3d054a3696d8785ec9e003754e6f6ba4dcced062386e` |
| Original `SHA256SUMS.txt` copy | `3f53d2c5745bcced55574fcb6bd961404e03d5f019a9ac0d4a5b21401bc50bff` |
| Staged GUI executable | `85a31060b0684a233bd305492e0e7a756698c4984d5142408c23bceff0825bba` matches the native smoke receipt |
| Staged `Qt6Core.dll` | `e719a1f1fbcdf8d1499d5e4eadf7357c16e2c87e9d13a71d25b682b7dade7052` differs from the modified Qt library in the native smoke receipt |

The native receipt tested the matching GUI with modified Qt `C86B1F8869534D821F3A5BCA36CF9A48C2BB8AD9867956C5C1B3F1DF1B839903`. Its three cases passed on the existing host. It records `CleanWindowsTest=false`. That evidence does not establish startup of the exact staged runtime or of this new source build as a package.

| Remaining item | Status and required evidence |
| --- | --- |
| Offline clean Windows installation | BLOCKED. A separate clean Windows environment was not identified. A later authorized check needs the exact manifest, offline unpack and relocation, GUI mock startup, exit and clean settings evidence. |
| Qt distribution | HOLD. Resolve original Qt per-object source coverage and applicable module, plugin, third-party and MSYS2 patch obligations. Record the chosen terms, notices, corresponding sources and replacement requirements for the exact package. |
| GCC runtime distribution | HOLD. Confirm historical compilation inputs and independent-module eligibility for the runtime exception against the exact included DLLs and notices. |
| CUDA distribution | HOLD. Establish actual host-build linkage and applicable redistribution terms for the exact candidate. Preserve the external driver and runtime requirements. |

The [original candidate report](VALIDATION_EVIDENCE/G3/windows-v014-owner-bundle-candidate-2026-12-02.md) remains historical. The source fix has no new private package. The next iteration should reconcile the displayed version with the bundle version and expose the selected backend clearly, followed by separately authorized clean-environment and package-specific review. No transfer or public release is authorized. Formal gates remain unchanged.
