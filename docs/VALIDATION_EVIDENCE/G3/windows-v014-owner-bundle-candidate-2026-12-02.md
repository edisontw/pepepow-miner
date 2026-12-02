# Windows v0.1.4 Owner bundle candidate — local review stage

**Date:** 2026-12-02 (Asia/Taipei)  
**Project source:** `60fa41c043599162d336b300516865e5494bb085`  
**Bundle tooling:** `a3755c47d1f94e5567ff78fbf6b549cd4f601379`  
**Disposition:** local review-only candidate; not transferred or release-cleared.

## Candidate identity

The candidate is staged at the ignored local build path
`build/candidate-owner-v014-review-20261202-closure5` in the bundle-tooling
worktree. It is not checked into Git. `SHA256SUMS.txt` covers 140 package files
and has SHA-256
`3f53d2c5745bcced55574fcb6bd961404e03d5f019a9ac0d4a5b21401bc50bff`.
`SBOM.spdx` is 75,018 bytes with SHA-256
`9e29bb88a7a54cacac3cc875dec341ba1b8b0eab0b62bc3b544dd5de54e469e6`.
The directory contains 141 files including the checksum manifest and contains
54 x64 PE executables/DLLs.

The package is built from the clean v0.1.4 source tree and build caches listed
in `BUILD-PROVENANCE.txt`. Source dependencies are pinned to PePe-core
`bc08108ceccd957c79040dc7fedc1d56d8d47f97`, OpenLibm
`9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`, and BLAKE3 1.5.1
`54930c95227daaac4dcf1eb3028e2f4e0768d139`. The OpenLibm local change is a
build-only CMake patch; the package records its hash, linked archive hash, and
the selected members from the three diagnostic link maps.

The Release toolchain records MSYS2 UCRT64 GCC 16.2.0, CUDA Toolkit 13.3.1,
Visual Studio 2022 MSVC host 14.44.35207, and the helper target architecture
`sm_86` (`PEPEPOW_CUDA_TEST_ARCHITECTURE=86`). The generic
`CMAKE_CUDA_ARCHITECTURES` cache entry is `75`; the actual helper target uses
`86`, which is why the project-specific target value and CMake cache hashes are
both preserved in the provenance. Cache SHA-256 values are:

| Build | Generator | CMake cache SHA-256 |
| --- | --- | --- |
| Desktop GUI | Ninja | `c79d23f1bb35afbd3259231f30def0e1280b56aa528f9b76d340ade5105a2559` |
| Native CPU/CUDA miners | Ninja | `5991cc5d2bc1bc070a2709e44ee68aa9f2684b26f3bd6aad922f5b37da9f4d1b` |
| CUDA helper and digest oracle | Visual Studio 17 2022 | `28f2216258da7eb4ae5d0c3faedc33e7e2c07a38c3216e6e90ea58d518b557cb` |

The GUI and native Release build commands exited 0; the final verification found
their targets up to date. The CUDA helper Release build command exited 0 and
recompiled/linked the helper and stage targets from the recorded source tree.
MSYS2 child compiler processes initially lacked the UCRT64/usr DLL directories
in the invoking PowerShell PATH; a process-local PATH prefix fixed this. No
global PATH or toolkit installation was changed.

| Staged executable | SHA-256 | Bytes |
| --- | --- | ---: |
| `pepepow-desktop-alpha.exe` | `85a31060b0684a233bd305492e0e7a756698c4984d5142408c23bceff0825bba` | 1,406,043 |
| `bin/pepepow-live-cpu-miner.exe` | `53b1a15f6144c29ca2a95437ad509fa33b39506317d8bb0df1ddc25e36de19f0` | 438,933 |
| `bin/pepepow-live-miner.exe` | `d47d44e5e9fde2f34485869b3e238eeab69d4ae3d4b69754f350135eea3915ca` | 826,143 |
| `cuda/pepepow-cuda-hoohash-search.exe` | `407b738a93de8b6c59fb036dfd645a8be179bb4639fd989f4d3692d2f2035435` | 431,616 |
| `cuda/pepepow-hoohash-digest-core-oracle.exe` | `cd22ba5b70a4a3a8b91fe1b700b86ea4bd67ea5f0301eddd132a865087d0550f` | 84,427 |

## Package checks

`Test-OwnerDesktopAlphaBundle.ps1` passed with exit code 0:

- Resolved the recursive x64 PE import closure for all 54 EXE/DLL modules.
- Verified SHA-256 for all 140 manifest entries and exact manifest file coverage.
- Verified SPDX file coverage, the package-owned Qt 6.12.0 SPDX inventory,
  package license text copies (including libgcc/libstdc++ `COPYING3` and
  `COPYING.RUNTIME`), runtime requirements, and non-bundling of Microsoft CRT
  DLLs.
- Loaded GUI and CPU/CUDA miner processes with a restricted PATH. CUDA helper
  and CPU digest oracle returned their expected exit code 64 when started with
  no arguments; this was a load smoke, not a device probe.
- Passed GUI mock settings/defaults/chart/privacy smoke under clean PATH with
  no mining and no network activity.
- Passed relocation smoke from a separate path.

The bundle excludes the Microsoft v14 runtime, Windows/UCRT system DLLs, NVIDIA
driver components, and the CUDA Toolkit. `RUNTIME-REQUIREMENTS.txt` states the
external Windows/UCRT, Microsoft Visual C++ v14 x64 redistributable 14.44+, and
compatible NVIDIA driver requirements. The included runtime inventory records
each bundled DLL's MSYS2 package/version, declared license metadata, hash, and
copied license texts.

## License review remains open

The bundle includes `LICENSE-REVIEW.txt`; it is an inventory, not clearance.
The following questions remain unresolved for this exact package:

1. Select and verify the applicable terms and source/notice/replacement duties
   for the staged Qt 6.12.0-2 modules, plugins, included third-party code, and
   MSYS2 package patches. The package-owned Qt SBOM lists license alternatives;
   it does not select a route for this bundle. Qt's official
   [licensing](https://doc.qt.io/qt-6.12/licensing.html) and
   [SBOM documentation](https://doc.qt.io/qt-6.12/sbom.html) describe the
   module-specific and third-party nature of that review.
2. Review the package-declared `custom` bzip2 and libpng entries against the
   exact copied package license texts.
3. Review exact OpenLibm linked-member notices, the included GCC `COPYING3` and
   `COPYING.RUNTIME` texts against the DLL package contents, and the pinned
   Core/HooHash/BLAKE3 notices. The [GCC runtime license documentation](https://gcc.gnu.org/onlinedocs/gcc-13.4.0/libstdc++/manual/manual/license.html)
   is included as a reference; this report does not make a legal conclusion.
4. Record Owner package review against the manifest SHA-256 before transferring
   the private test candidate.

The candidate remains local until these package-specific questions are
resolved. This work does not alter formal G0–G5 status, Distribution License
Compliance, or ADR-0001 Proposed status. The 10,005-case parity corpus and the
historical incomplete 24-hour soak were not rerun; no live pool was used.
