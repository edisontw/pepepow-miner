# Research 08 P0 — Independent Core/OpenLibm Oracle Parity

**Date:** 2026-12-10 (Asia/Taipei)  
**Purpose:** Independently validate the round-two system-libm mirror and tiered candidate against pinned PEPEPOW Core/OpenLibm. This is offline research evidence, not a release gate or performance benchmark.

## Source identity

- Miner worktree started at PR #87 exact head 1b0bca6a0859b3bc68602cf0dafa0eda7db34da2.
- PEPEPOW Core: bc08108ceccd957c79040dc7fedc1d56d8d47f97; HooHash source blob 7337a51806b6e4db87711cb8776332032c86724d; BLAKE3 source blob 9becead0a00cd05fd707f454b7d890beabac598d.
- OpenLibm: 9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d. Both dependency worktrees were clean in native Windows Git; WSL status was checked with core.autocrlf=true to match the Windows checkout.
- Environment: WSL2 on DESKTOP-PNBFBQE, Ubuntu 24.04.4 LTS x86-64, GCC/G++ 13.3.0, CMake 3.28.3, Ninja 1.11.1.

## Build and linkage

OpenLibm was built from the exact pinned local Git checkout as a static archive:

    cmake -S /mnt/d/Dev/pepepow-deps/openlibm -B <workspace>/R08-import-20261210/build-r08/openlibm -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF

Observed OpenLibm compile options include -O3 -DNDEBUG -ffp-contract=off -fno-fast-math -fno-rounding-math -fno-math-errno -fno-builtin -std=c99, plus source-project architecture and warning flags. The build completed, with GCC warnings in lgamma_r and lgammaf_r about nadj possibly being uninitialized. This warning was not suppressed.

The independent oracle used the repository source tools/gpu/hoohash_digest_core_oracle.c, unmodified pinned Core HooHash/BLAKE3 sources, and the pinned OpenLibm static archive. Compiler/link options were -std=c11 -O2 -fno-fast-math -ffp-contract=off -frounding-math -fno-builtin -DHAVE_OPENLIBM=1, the exact Core source path definition, Core/OpenLibm include paths, and -Wl,-z,defs -Wl,-Map=<oracle map>. No system -lm was linked. The resulting ELF dynamically depends only on libc and the Linux loader; nm found no unresolved dynamic math functions, while the executable contains OpenLibm definitions for cos, exp, sin, and sqrt. The full compiler/link trace and symbol audit are preserved in build-link-evidence.txt in the original research evidence package below.

## Tests and result

- fallback_probe --fixture reproduced the stored Q22 row-truncation failure: strict-mirror digest 8c72414dcfe7b6abdb3c4839a9fab5bebb953c58f18c5eb45168d3c984197879, Q22 digest bf1dad59298f10a3f738b30a09cc480e79d6321fea5cc35b13924a271de1a0ea, certificate reason 2, cell 639, row 9.
- compare_pinned_oracle.py checked all five fixed KATs and all 100,000 nonce cases from shard0–shard3.
- Result: 5/5 KATs and 100,000/100,000 complete 32-byte digests matched among pinned Core/OpenLibm, the strict system-libm mirror, and Q22 → Q28 → FP64 tiered output. No numerical mismatch occurred.
- Per-header transcript hashes are in pinned-oracle-parity.json. The original four corpus CSVs and mismatch fixtures are preserved under original-packages/round2/.
- This is the prior synthetic 100,000-case corpus. It does not replace the planned frozen one-million-case corpus and does not certify the mixed-precision algorithms beyond these exact inputs.

## Artifact hashes

- OpenLibm libopenlibm.a: 08bcb47abaab6d0c40b45195311717a6be376347486f89166fcc73768d1e3880
- Pinned Core/OpenLibm oracle executable: 2ab8a370c9ccee6fccb55c18842be71b45975a8e4ae738888c859ca516f96404
- Mirror/tiered exporter: 261e432a52d04a67ab363434c70f8d8cd870e2798ccb8e0cd7896cbf12475fb7
- Oracle linker map: ee9007f19f475365b044416e1eec457a642d9d171e6abfa6afa0834de82c973d
- Compiler/link evidence: 923b66c1bb75f322af4aa475c296e12040dda5734a5f67f43ec5a8dd4fb74730

The executable, static archive, and linker map remain local build artifacts and are not committed. This run did not change the production engine, connect to a pool, or measure performance. Formal acceptance gates and distribution status are unchanged.
