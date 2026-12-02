# Windows v0.1.4 Owner candidate input preflight

**Result: INPUT PREFLIGHT ONLY. No Owner bundle or package files were generated.**
This report records five executable inputs and targeted build/runtime evidence;
it is not the final bundle manifest, SBOM, license clearance, or Owner acceptance.

## Source and build provenance

The executable inputs were built from the code tree at `8b335dc6b00db9be094b1df0111ad6ab332d7270`
(PR #82 merge). PR #83 later merged as `4d8b71f10db93403110b3e7e8cd710f89ade73f5`;
it updates the bundle input preflight and documentation, not C/C++/CUDA build
sources. The exact source baseline for these binaries is therefore recorded as
`8b335dc`, not represented as a rebuild from the later docs/tooling merge.

- Windows native Release miner build: UCRT64 GCC/G++ 16.2.0, Ninja, Release;
  pinned PePe-core `bc08108ceccd957c79040dc7fedc1d56d8d47f97`, OpenLibm
  `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`, OpenSSL 4.1.0 DLL import library,
  `PEPEPOW_ENABLE_PROCESS_TEST_HOOKS=OFF`.
- Desktop Alpha GUI: UCRT64 GCC/G++ 16.2.0, Qt 6.12.0, Release,
  `PEPEPOW_ENABLE_PROCESS_TEST_HOOKS=OFF`, `BUILD_TESTING=OFF`.
- CUDA helper and full pinned-Core digest oracle: VS CMake 3.31.6, MSBuild
  17.14.60, MSVC 19.44.35230, CUDA Toolkit build 13.3.1 (`nvcc` 13.3.73),
  `sm_86`.

## Candidate executable inputs

These hashes cover only the five executable inputs. They do not cover any Qt,
MinGW, OpenSSL, Microsoft, CUDA, or operating-system runtime files that a final
bundle may contain.

| Input | SHA-256 |
| --- | --- |
| `pepepow-desktop-alpha.exe` | `ae62dae0f1363f70a65d788f64152e5c580ac92ce7b28b594e25145e4e05e47d` |
| `pepepow-live-cpu-miner.exe` | `53b1a15f6144c29ca2a95437ad509fa33b39506317d8bb0df1ddc25e36de19f0` |
| `pepepow-live-miner.exe` | `d47d44e5e9fde2f34485869b3e238eeab69d4ae3d4b69754f350135eea3915ca` |
| `pepepow-cuda-hoohash-search.exe` | `407b738a93de8b6c59fb036dfd645a8be179bb4639fd989f4d3692d2f2035435` |
| `pepepow-hoohash-digest-core-oracle.exe` | `f1bf9dd770ea766e6cedef35a30f1c6c47c1b14e64c598963edba04ba7b467fc` |

The PowerShell parser and `-InspectInputsOnly` path passed with these explicit
Release artifacts and the CUDA build cache. The command printed their hashes
and CMake source directory; the selected output path remained absent.

## Validation

- Fresh native Release build completed; its focused Windows CTest suite passed
  **14/14**.
- Fresh Release GUI built with process-test hooks disabled. English and
  Traditional Chinese mock-mode smoke checks both passed.
- CUDA helper and full pinned-Core digest oracle built in Release with the
  recorded VS CMake/MSVC/CUDA toolchain. The RTX 3060 persistent
  cache/KAT contract passed **1/1** after this build; the unaffected 10,005-case
  full digest corpus was not rerun.
- A Release CUDA device probe with `PATH` limited to `System32` and `Windows`
  reported `status=ok`, driver API 13.3, runtime 13.3, and the RTX 3060
  (`sm_86`). This confirms that the probe did not need the CUDA Toolkit `bin`
  directory on `PATH`; it is not a relocated bundle smoke test.
- The helper PE import table lists Windows and Microsoft C/C++ runtime DLLs;
  no CUDA runtime DLL appears in that import list. The device probe resolves
  the installed RTX 3060 through the local NVIDIA driver. These observations
  do not determine Toolkit redistribution terms or complete package closure.

The initial native Release configuration selected static OpenSSL and failed at
link time on `BCryptGenRandom`. Reconfiguring this build to use the installed
OpenSSL DLL import library succeeded and matches the bundle's runtime model; no
source or HooHash arithmetic changes were made. An initial CUDA rebuild invoked
the MSYS2 CMake against a VS-generated cache; rerunning with the VS CMake
recorded above completed the helper build. The successful CUDA build emitted
CUDA-header code-page warnings and an NVCC warning that the existing `shared`
runtime option is deprecated; no warning-suppression or arithmetic change was
made.

## Runtime and license review still pending

Local MSYS2 metadata identifies these candidate runtime packages: Qt 6.12.0-2
(`mingw-w64-ucrt-x86_64-qt6-base`), MinGW GCC/libstdc++ 16.2.0-7,
libwinpthread 14.0.0.r598.ge3d18511f-1, and OpenSSL 4.1.0-1 (declared
Apache-2.0). The bundle's expected Qt/plugin dependency closure also includes
`mingw-w64-ucrt-x86_64-libpng` 1.6.59-2; its package metadata marks its
license `custom`.
The builder copies Microsoft VC runtime files from the local System32 directory;
the observed files report version 14.52.37029.0. The CUDA overlay is 13.3.1 and
contains NVIDIA's CUDA Software License Agreement. These are package inventory
observations, not conclusions that their terms permit a specific distribution.

Before making an Owner private bundle, the project still needs the exact
`windeployqt` and transitive DLL closure, per-file source/version/license
inventory, complete applicable license texts, package-specific review, exact
bundle SHA-256 manifest, runtime requirements, source/build provenance and a
restricted-PATH relocated smoke test. A Windows OpenLibm link-member map and
the applicable notices for those exact members are also pending. No binary was
copied into a bundle, no package was delivered, and no public release or pool
connection was made. `THIRD_PARTY_NOTICES.md` remains the compliance authority
and Distribution License Compliance remains pending.

Formal G0–G5 statuses, ADR-0001 `Proposed`, and the historical 24-hour soak's
`INCOMPLETE` status are unchanged.
