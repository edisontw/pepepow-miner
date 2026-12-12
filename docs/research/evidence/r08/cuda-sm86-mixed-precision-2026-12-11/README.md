# R08 — Native sm_86 Mixed-Precision and Exact-Path Study

**Run date:** 2026-12-11 (Asia/Taipei)
**Status:** Offline research only. No default engine, production mining path, pool connection, or binary release changed.

## Scope and source identity

This GPU round began from miner commit `e2c146181dd5704e22fcceaa587f4260496c88d` and is stacked on the CPU research update at PR #87 head `604531882d615cd3a7bc260bc6e9fa9a269501a1`.

The independent digest oracle uses PEPEPOW Core `bc08108ceccd957c79040dc7fedc1d56d8d47f97` and OpenLibm `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`. The one-million-nonce schedule is the CPU P1 corpus: 10 historical headers, 5 stored Q22 failure headers, and 385 deterministic randomized headers; each header has 2,500 nonce cases, all low-byte values are covered, and uint32 wrap boundaries are included. This is a synthetic screening corpus, not one million independent historical blocks. See [CPU P1 corpus and precision results](../million-nonce-precision-2026-12-11/README.md).

The five historical KATs and 100,000-case pinned-oracle check are recorded in the [P0 independent-oracle evidence](../independent-oracle-parity-2026-12-10.md).

The GPU comparer requires each full 32-byte device digest to match both the independent Core/OpenLibm oracle and the strict-FP64 transcript. Experimental engines are offline full-digest test targets. The production path and mandatory CPU candidate verification were not changed.

## Native environment and flags

- Host: `DESKTOP-PNBFBQE`, native Windows x64.
- Device: NVIDIA GeForce RTX 3060, compute capability 8.6, 12 GiB VRAM.
- CUDA: toolkit 13.3.1 (nvcc 13.3.73); driver/runtime API 13.3.0.
- Host compiler: MSVC 19.44.35230.0, Visual Studio 2022; CMake/Ninja Release.
- CUDA target: CMake emitted `--generate-code=arch=compute_86,code=[compute_86,sm_86]`; flags were `--fmad=false --ftz=false --prec-div=true --prec-sqrt=true -Xptxas=-v`.
- Oracle flags: GCC `-std=c11 -O2 -fno-fast-math -ffp-contract=off -frounding-math -fno-builtin`, linked to the pinned static OpenLibm archive.
- Core oracle: separately built against pinned Core and static OpenLibm; not a system-libm mirror.

Build outputs and full transcripts stayed outside Git under `R08-import-20261210/build-r08`.

## Native parity and candidate recall

The final native CTest run passed all 8 10,000-nonce full-digest tests: strict FP64, zero-vector skip, Q28, Q28 plus zero skip, adaptive Q22/Q28, FP64 LUT, BLAKE3 midstate, and integer selector.

The FP64 LUT plus zero-skip variant matched **1,000,000/1,000,000** pinned Core and strict digests, with zero target-candidate misses at the 4-, 8-, and 12-bit synthetic target ladder: 62,907, 3,957, and 250 Core-positive cases. The BLAKE3-midstate and integer-selector variants also each matched the complete million-digest transcript.

| Mode | Full-digest result on 1M | 4-bit FN | 8-bit FN | 12-bit FN |
| --- | ---: | ---: | ---: | ---: |
| CPU strict-FP64 transcript vs Core/OpenLibm | 1,000,000 exact | 0 | 0 | 0 |
| Q28 RNE + simple LUT + zero skip | 1,000,000 exact | 0 | 0 | 0 |
| Modular Q22 UINT32 RNE + LUT | 30 mismatches | 1 | 1 | 0 |
| Q24 RNE + LUT | 5 mismatches | 1 | 1 | 0 |
| Q22 → Q28 → strict adaptive fallback + LUT | 1,000,000 exact | 0 | 0 | 0 |
| FP64 LUT + zero skip + BLAKE3 midstate | 1,000,000 exact | 0 | 0 | 0 |
| FP64 LUT + zero skip + integer selector predicate | 1,000,000 exact | 0 | 0 | 0 |

The 30 Q22 and 5 Q24 GPU mismatch rows include each 80-byte header and both complete 32-byte digests. Their (job, nonce, header, strict digest, candidate digest) tuples exactly match the CPU P1 failures: [Q22 fixtures](q22-mod32-rne-mismatches.csv) and [Q24 fixtures](q24-rne-mismatches.csv). These are failed-precision cases, not Core consensus failures.

At 4 bits, Q22 and Q24 each recovered 62,906 of 62,907 Core-positive cases; at 8 bits each recovered 3,956 of 3,957; both recovered all 250 positives at 12 bits. These synthetic recall counts do not make either inexact engine suitable for mining or candidate submission.

For the exact engines, effective candidate throughput on this corpus is arithmetically equal to raw event throughput at those three thresholds because observed recall was 100%. This is not an accepted-share or live-mining effective rate; those were not measured.

## Paired RTX 3060 timing

Each pair used alternating engine order over 8 repetitions and 10,000 full digests across four 2,500-nonce templates. The CUDA-event pipeline rate sums prepare, matrix/LUT generation, and digest-kernel intervals; it excludes oracle, host setup, allocations, transfers, and output. It is not accepted-share hashrate. The paired delta is the median of eight per-repetition percentages and can differ slightly from the percentage of marginal medians.

| Comparison | Reference median | Experimental median | Paired delta | Million-case result |
| --- | ---: | ---: | ---: | --- |
| Strict FP64 → zero-vector skip | 80,166.69 H/s | 82,341.05 H/s | +3.036% | Exact |
| Strict FP64 → Q28 RNE | 82,975.75 H/s | 82,904.63 H/s | +0.009% (noise-level) | Exact observed |
| Strict FP64 → Q28 LUT + zero skip | 82,987.80 H/s | 85,866.76 H/s | +3.410% | Exact |
| Strict FP64 → Q28 LUT | 83,057.28 H/s | 83,357.51 H/s | +0.344% | Exact |
| Strict FP64 → Q22 modular + LUT | 83,057.25 H/s | 83,575.46 H/s | +0.587% | 30 mismatches |
| Strict FP64 → Q24 + LUT | 83,090.13 H/s | 83,490.44 H/s | +0.469% | 5 mismatches |
| Strict FP64 → adaptive Q22/Q28 LUT fallback | 86,027.50 H/s | 45,299.87 H/s | −46.887% | Exact |
| Strict FP64 → FP64 LUT + zero skip | 83,044.91 H/s | 86,493.81 H/s | +4.055% | Exact |
| FP64 LUT + zero skip → plus BLAKE3 midstate | 86,346.96 H/s | 86,324.44 H/s | +0.006% (noise-level) | Exact |
| FP64 LUT + zero skip → integer selector | 86,514.10 H/s | 86,448.24 H/s | −0.085% | Exact |

The FP64 simple-branch LUT plus exact zero-vector skip is the useful measured exact-path gain in these pairs. Q28 combined with LUT and zero skipping was also faster in this screening, but Q28 still has no general precision proof. BLAKE3 midstate lowered per-nonce preparation from 72 to 40 registers, without improving full-pipeline throughput. The bitwise selector predicate implements the same comparison as the FP64 transform for nonnegative finite products, with the original transform retained for exceptional values. It remained exact on the corpus but added no speed. Adaptive fallback overhead erased its approximate-work savings.

On the million-case, 800-segment replay, FP64 LUT plus zero skip measured 75,316.66 event-pipeline digests/s; BLAKE3 midstate measured 75,022.41. The different rate from 10,000-case pairs reflects the replay's many small nonce-boundary segments. Neither figure is a sustained miner rate.

In one paired FP64-LUT batch, median per-template CUDA events were 0.404 ms for first-pass preparation, 1.190 ms for matrix plus LUT generation, and 27.310 ms for digest calculation. For a 10,000-nonce batch, the explicitly allocated stage buffers total about 1.14 MiB, excluding CUDA context/runtime allocations; the matrix/LUT buffer is 544 KiB of that amount. The event figures include host-queued device idle time and are initialization measurements for this one-shot harness, not persistent-engine job-switch latency.

The runtime resource model reported the following `calculateDigests` resource counts. The fixed-point and exact LUT variants have the same reported kernel limits; the adaptive fallback keeps more state live. Occupancy is theoretical, not observed.

| Engine family | Registers/thread | Local stack bytes/thread | Theoretical warp occupancy |
| --- | ---: | ---: | ---: |
| Strict/zero-skip, Q28, Q22, Q24, FP64 LUT, midstate, integer selector | 80 | 688 | 50.0% |
| Adaptive Q22/Q28 fallback | 88 | 752 | 41.7% |

The standard per-nonce BLAKE3 preparation uses 72 registers/thread and 64 local bytes (58.3% theoretical occupancy); the midstate preparation uses 40 registers and 64 local bytes (100% theoretical occupancy by the runtime model). ptxas reported zero spill loads/stores for these compiled kernels.

## Resources and measurement limits

For the FP64 LUT + zero-skip full-digest kernel, CUDA reported 80 registers/thread, a 688-byte local stack frame, and theoretical 50% warp occupancy on sm_86. ptxas reported zero spill loads/stores. Stack/local memory and spills are distinct measurements. The BLAKE3-midstate per-nonce preparation kernel used 40 registers and a 64-byte stack frame, also with zero spill loads/stores. These are compiler and resource-model outputs; achieved occupancy was not measured.

The FP64 LUT adds 512 KiB beside the 32 KiB matrix. Device-level memory was not sampled per variant. Nsight Compute (`ncu`), `nvdisasm`, and `cuobjdump` were unavailable in the toolkit overlay, so achieved occupancy, SASS, stalls, bandwidth, and cache-hit rates remain unmeasured. Board power was not synchronized with kernel intervals; power, hashes/joule, and energy are unmeasured.

The Lab Pool API labels its metric as a pool-side hashrate estimate, and the PEPEPOW mining guide tells miners to confirm accepted shares on the pool dashboard. This stage reports raw offline CUDA-event digests, so the figures are different measurements. The 5/10/20/40/60 MH/s research milestones were **not reached**: the best paired stage result was about 0.086 MH/s and is not directly comparable to the pool estimate. No live-pool or accepted-share run was made. See the [PEPEPOW mining guide](https://pepepow.net/mining/) and [Lab Pool API metric definitions](https://pool.pepepow.net/api.html).

## Reproducing the full target set

Run in a Visual Studio 2022 x64 developer environment with CUDA 13.3.1 on PATH. The pinned dependency directories below are the local checkouts used for this run.

```powershell
$Repo = 'C:/Users/yench/.codex/worktrees/r08-gpu-exact-optimizations/pepepow-miner'
$Build = 'C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/native-gpu-zero-skip'
$Evidence = 'C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08'

cmake -S "$Repo/tools/gpu" -B $Build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl -DCMAKE_C_COMPILER=cl -DCMAKE_CUDA_HOST_COMPILER=cl -DCMAKE_CUDA_COMPILER='D:/Dev/pepepow-cuda-toolkit-13.3.1-overlay/bin/nvcc.exe' -DCMAKE_CUDA_ARCHITECTURES=86 -DPEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS=ON -DPEPEPOW_CUDA_FULL_DIGEST_TESTS=ON -DPEPEPOW_CUDA_FULL_DIGEST_10000_TESTS=ON -DPEPEPOW_CUDA_ZERO_VECTOR_SKIP_TESTS=ON -DPEPEPOW_CUDA_Q28_RNE_TESTS=ON -DPEPEPOW_CUDA_Q28_ZERO_SKIP_TESTS=ON -DPEPEPOW_CUDA_Q22_MOD32_ENGINE=ON -DPEPEPOW_CUDA_Q24_RNE_ENGINE=ON -DPEPEPOW_CUDA_ADAPTIVE_Q22_Q28_TESTS=ON -DPEPEPOW_CUDA_FP64_SIMPLE_LUT_TESTS=ON -DPEPEPOW_CUDA_BLAKE3_MIDSTATE_TESTS=ON -DPEPEPOW_CUDA_INTEGER_SELECTOR_TESTS=ON -DPEPEPOW_CORE_SOURCE_DIR='D:/Dev/pepepow-deps/PePe-core' -DPEPEPOW_OPENLIBM_SOURCE_DIR='D:/Dev/pepepow-deps/openlibm' -DPEPEPOW_OPENLIBM_LIBRARY="$Evidence/openlibm-msys/libopenlibm.a" -DPEPEPOW_TRANSFORM_ORACLE_COMPILER='D:/Dev/msys64/ucrt64/bin/gcc.exe' -DPEPEPOW_CUDA_TEST_ARCHITECTURE=86 -DCMAKE_CUDA_FLAGS=-Xptxas=-v

cmake --build $Build --target pepepow-cuda-hoohash-digest-stage pepepow-cuda-hoohash-digest-stage-zero-skip pepepow-cuda-hoohash-digest-stage-q28-rne pepepow-cuda-hoohash-digest-stage-q28-zero-skip pepepow-cuda-hoohash-digest-stage-q22-mod32 pepepow-cuda-hoohash-digest-stage-q24-rne pepepow-cuda-hoohash-digest-stage-adaptive-q22-q28 pepepow-cuda-hoohash-digest-stage-fp64-simple-lut pepepow-cuda-hoohash-digest-stage-blake3-midstate pepepow-cuda-hoohash-digest-stage-integer-selector --parallel 8

ctest --test-dir $Build -R 'hoohash_cuda_(full_digest_10000_nonce_parity|zero_vector_skip_10000_nonce_parity|q28_rne_10000_nonce_parity|q28_zero_skip_10000_nonce_parity|adaptive_q22_q28_10000_nonce_parity|fp64_simple_lut_10000_nonce_parity|blake3_midstate_10000_nonce_parity|integer_selector_10000_nonce_parity)' --output-on-failure

python "$Repo/tools/research/r08/compare_cuda_million_to_core.py" --test-script "$Repo/tests/test_cuda_hoohash_digest.py" --oracle "$Build/pepepow-hoohash-digest-core-oracle.exe" --device-stage "$Build/pepepow-cuda-hoohash-digest-stage-fp64-simple-lut.exe" --corpus "$Evidence/p1-million/r08-million-templates.csv" --manifest "$Evidence/p1-million/r08-million-manifest.json" --strict-reference "$Evidence/p1-million-full/strict_reference_digests.csv" --out-dir "$Evidence/cuda-fp64-lut-zero-skip-million"

python "$Repo/tools/research/r08/benchmark_cuda_exact_variant.py" --test-script "$Repo/tests/test_cuda_hoohash_digest.py" --oracle "$Build/pepepow-hoohash-digest-core-oracle.exe" --reference-stage "$Build/pepepow-cuda-hoohash-digest-stage.exe" --experimental-stage "$Build/pepepow-cuda-hoohash-digest-stage-fp64-simple-lut.exe" --reference-name strict --experimental-name fp64_lut_zero_skip --out-dir "$Evidence/cuda-fp64-lut-zero-skip-paired" --repeats 8 --batch-count 10000 --cuda-bin 'D:/Dev/pepepow-cuda-toolkit-13.3.1-overlay/bin' --transform-bin 'D:/Dev/msys64/ucrt64/bin'
```

## Artifact identity and modified files

- Corpus template CSV SHA-256: `4b2b6763f2e08dfbce58d751af2768b869c3a84c638de0e7a2463ddb1fae8a35`.
- Corpus manifest SHA-256: `9b248b046ae0f45b2561dc5a8467db909a9223992030007568a8d263bc6aa154`.
- Expanded nonce schedule SHA-256: `6845c2952ffb5f666814ecc2f8bf380a2785b2a4be418a60bdf4c5c8399ce821`.
- Strict million-digest transcript SHA-256: `80449dffc833d6e457309b1ba74417ab51aa7f5ff0205521f3c6fdbde09eb2aa`.
- Core/OpenLibm oracle executable SHA-256: `b9e837831921a51617d68914837a952aa492ff01c11549e0e9b89863cdfb8cc2`.
- FP64-LUT + zero-skip CUDA executable SHA-256: `4d50675e0f9c1cb65f7353e7ec080153593175f607da7cb7ce27b2aab7a2e61c`.
- BLAKE3-midstate CUDA executable SHA-256: `cea5a6cbc1f05bc7baf176731efbd1386ea31d7ac6ff7bfd1d32645336798541`.
- Integer-selector CUDA executable SHA-256: `8c022d33da7085910d06450b2cf2fb0a90ea53ca469e38b3893f0c03d18c87d2`.
- CUDA test helper SHA-256: `9a144298384ff0ac888861999b8f3efb3647b8b9c066c52a1a4ea2220ffb4de4`.
- CUDA source SHA-256: `fba6ad6a49945abe50314da0ef03fe66c7fa64d26ac42a639e84a5ad8d6ffd44`.
- CMake source SHA-256: `b8ab75d963865a40e35f88027f64923c5e1c98f35b98d3f766046cd1f1b5b937`.
- Million comparer SHA-256: `ca9af1e0167d5634ca040f097dcabf4444602f4143e37bf0635ca0dd9a76658c`.
- Paired benchmark runner SHA-256: `49ef8c5b0f28e7c671ef3c3ae7ef638894b243c6fd0e311f14e10cd082ad0af8`.
- Committed Q22 mismatch CSV SHA-256: `7c1ceb9d25fdf8441d12716a783b8e4deea346346cf98c817c32cd1092acd9f1`.
- Committed Q24 mismatch CSV SHA-256: `eb6da7ca51ff0e48699eb3fcf38be3c1eb9f679c1ac1b3595a239be601959305`.
- Integer-selector GPU digest stream SHA-256: `9f4c8b7660b5cb055097fac83aa63fe64caf7111b0d92af745602084314a08b8`, identical to Core/OpenLibm and strict-reference streams.

## Local artifact identity audit (2026-12-12)

This read-only audit compared the retained Windows build outputs and reports. It did not execute a binary or rerun a CUDA corpus.

The retained FP64-LUT million-digest report at `R08-import-20261210/build-r08/cuda-fp64-lut-million/cuda-million-parity-report.json` records device executable SHA-256 `3a3779a1beeefb45339a4f0d01783a0169bfbaafe68605cad90d7eeae984265f` and Core/OpenLibm oracle executable SHA-256 `c0ca96c381a6224bf067e3617df75c3b4fca7477465901566e4a99c826fb556c`. It records one million nonces and zero mismatches. Its corpus, manifest, strict-reference transcript, and digest-stream hashes match the entries above.

The first retained FP64 paired summary records the same `3a3779...` device executable and `c0ca96...` oracle. The later `cuda-integer-selector-paired-bench-final/paired-benchmark-summary.json` records FP64-LUT executable SHA-256 `2babcd33fd69b5dbad3fec5213d732ea781bbb418a6f9e665ec148172e29ad85`, integer-selector executable SHA-256 `8c022d33da7085910d06450b2cf2fb0a90ea53ca469e38b3893f0c03d18c87d2`, and oracle SHA-256 `b9e837831921a51617d68914837a952aa492ff01c11549e0e9b89863cdfb8cc2`. The runner version used for that summary hashed the executable paths only when writing the summary; those hashes identify the files at summary time, not necessarily the exact bytes used in every repetition.

The FP64 executable SHA-256 `4d50675e0f9c1cb65f7353e7ec080153593175f607da7cb7ce27b2aab7a2e61c` listed above cannot be mapped to a retained binary or JSON report in the audited `build-r08` tree. The reproduction command names `cuda-fp64-lut-zero-skip-million` as its output directory, but that directory is absent; the retained million-digest report is under `cuda-fp64-lut-million` and records `3a3779...`/`c0ca96...`. The `4d50675...` value remains an unreconciled value from the earlier artifact table. Do not attribute it, or the `b9e837...` oracle from the later selector run, to the retained FP64 million-digest report.

The current files in `native-gpu-zero-skip` are a later build: FP64-LUT executable SHA-256 `26a52507c27b34db1714ed39438241c38e92dcc4f957fb7721ead330ab059e34`, integer-selector executable SHA-256 `20deb5abcde17546216219e0c58aba6b8b5ded8ae67e32940f38ab352c82cbe2`, and oracle SHA-256 `1188f70c1c0bc59f4e231d98186dade10095d8e0b6078f20d5123bf81db36427`. The existing 10,000-nonce CTest log records FP64-LUT parity with pinned Core/OpenLibm; its report does not embed executable hashes. These current files do not replace the missing historical million-run executables. The build cache also has `PEPEPOW_CUDA_BOUNDED_SEARCH_TESTS=OFF`, so it does not provide the bounded-search executable.

The tracked CUDA source and CMake file still hash to `fba6ad6a49945abe50314da0ef03fe66c7fa64d26ac42a639e84a5ad8d6ffd44` and `b8ab75d963865a40e35f88027f64923c5e1c98f35b98d3f766046cd1f1b5b937`, respectively. At the audited source head `2888f1f7dff8b3550a8c3094fc4b3603d9e58a43`, the tracked paired-runner hashed to `80addd869562d51f620d3bff398233d720b4e21d395450dd22415d8caa02f739`, not the `49ef8c...` value in the artifact table; the original runner bytes were not retained with the paired summary. Consequently, the exact origin of the `4d50675...` executable and `49ef8c...` runner hashes is unresolved from the retained files.

The paired runner now snapshots and verifies its own file, the oracle, the test script, and each engine executable before and after every repetition. It writes a run manifest before measurement and rejects a non-empty output directory, so a later rebuild cannot silently replace the recorded identity or mix with earlier run files. This improves future provenance; it does not reconstruct the missing historical artifacts.

## Commands actually run for the final selector comparison

These commands ran in the Visual Studio 2022 x64 developer environment established by `VsDevCmd.bat`, using the existing pinned build tree:

```text
cmake -S C:/Users/yench/.codex/worktrees/r08-gpu-exact-optimizations/pepepow-miner/tools/gpu -B C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/native-gpu-zero-skip -DPEPEPOW_CUDA_INTEGER_SELECTOR_TESTS=ON -DCMAKE_CUDA_FLAGS=-Xptxas=-v
cmake --build C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/native-gpu-zero-skip --target pepepow-cuda-hoohash-digest-stage-integer-selector --parallel 8
ctest --test-dir C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/native-gpu-zero-skip -R hoohash_cuda_integer_selector_10000_nonce_parity --output-on-failure
python tools/research/r08/compare_cuda_million_to_core.py --test-script tests/test_cuda_hoohash_digest.py --oracle C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/native-gpu-zero-skip/pepepow-hoohash-digest-core-oracle.exe --device-stage C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/native-gpu-zero-skip/pepepow-cuda-hoohash-digest-stage-integer-selector.exe --corpus C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/p1-million/r08-million-templates.csv --manifest C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/p1-million/r08-million-manifest.json --strict-reference C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/p1-million-full/strict_reference_digests.csv --out-dir C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/cuda-integer-selector-million
python tools/research/r08/benchmark_cuda_exact_variant.py --test-script C:/Users/yench/.codex/worktrees/r08-gpu-exact-optimizations/pepepow-miner/tests/test_cuda_hoohash_digest.py --oracle C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/native-gpu-zero-skip/pepepow-hoohash-digest-core-oracle.exe --reference-stage C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/native-gpu-zero-skip/pepepow-cuda-hoohash-digest-stage-fp64-simple-lut.exe --reference-name fp64_lut_zero_skip --experimental-stage C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/native-gpu-zero-skip/pepepow-cuda-hoohash-digest-stage-integer-selector.exe --experimental-name integer_selector --out-dir C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/cuda-integer-selector-paired-bench-final --repeats 8 --batch-count 10000 --cuda-bin D:/Dev/pepepow-cuda-toolkit-13.3.1-overlay/bin --transform-bin D:/Dev/msys64/ucrt64/bin
ctest --test-dir C:/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/native-gpu-zero-skip -R 'hoohash_cuda_(full_digest_10000_nonce_parity|zero_vector_skip_10000_nonce_parity|q28_rne_10000_nonce_parity|q28_zero_skip_10000_nonce_parity|adaptive_q22_q28_10000_nonce_parity|fp64_simple_lut_10000_nonce_parity|blake3_midstate_10000_nonce_parity|integer_selector_10000_nonce_parity)' --output-on-failure
```

The segment transcripts and reports remain in the local evidence package and are not committed. The exact historical executable is not retained for every run; see the artifact identity audit above. Tracked files are GPU source, the two runner scripts, this report, the research index, and 35 complete Q22/Q24 mismatch rows. Starting source SHA: `e2c146181dd5704e22fcceaa587f4260496c88d6`. The final GPU commit SHA is recorded by the stacked PR branch.

Next implementation priority: profile the exact FP64 LUT + zero-skip kernel's nonlinear cost, local-memory accesses, and branch divergence when Nsight Compute/PTX/SASS tools are available. Keep energy and accepted-share rates pending.

## Follow-up CMake configuration review

The zero-vector-skip option guard now requires full-digest tests, transform diagnostics, and `BUILD_TESTING=ON`, matching the block that defines its executable and CTest entry. A fresh negative CMake configure was attempted with those tests enabled and diagnostics disabled, but compiler discovery stopped first: the isolated MSVC try-compile failed with C1902 before `project()` completed, so the configure-level negative check did not reach the guard. The condition was reviewed in source; no configure-level pass is claimed.
