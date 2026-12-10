# Research 08 CPU package import and provenance

**Date:** 2026-12-10 (Asia/Taipei). The source packages are retained under round1/ and round2/ with their original internal paths. Only text, source, CSV, and JSON evidence is committed; the ZIP archives, executables, build trees, static libraries, and linker map are not.

## Archive identity and integrity

| Package | Local ZIP SHA-256 | Supplied reference | Internal manifest |
| --- | --- | --- | --- |
| R08_AB_CPU_PRECISION_ROUND1.zip | f84975416de7603a7552573234b598f92e7342db7dd0f8b1053627b06ff3801e | Match | 28 entries verified |
| R08_B_CPU_PRECISION_ROUND2.zip | 4a1516a79c1d44f03d65ce3780abe78879cbd7d3e3d1bc1feb5d1d8dafc10b69 | The task/handoff string 4a1516a79c1d44f03d65ce3780abe78879cbd7d3e1d8dafc10b69 is only 53 characters and is not a valid 64-hex SHA-256 value; it does not match the archive | 33 entries verified |

The two copies of each ZIP in D:\Dev\pepepow-r08-input\ and C:\Users\yench\Downloads\ had identical byte lengths and SHA-256 values. The round-two archive's measured SHA-256 is the value recorded above; its SHA256SUMS.txt and all extracted entries verify. Both manifests were checked again after copying the originals into this directory.

## CSV reconciliation

The two summary CSVs already present in PR #87 had a leading dataframe index column absent from the ZIP originals. The report values and row order matched, but the files were not exact copies. The indexed CSVs were replaced with the original package bytes. Each committed summary CSV now has the same SHA-256 and byte content as its corresponding source:
- round 1: original-packages/round1/r08_cpu_research/combined_sweep.csv
- round 2: original-packages/round2/combined.csv

The narrative reports remain the submitted historical summaries. Their reported totals and key precision results were checked against the original READMEs, raw summary CSVs, shard data, and fixture. Their statements that the independent oracle and physical CUDA validation were still pending describe the original research run; the subsequent P0 result is recorded separately in independent-oracle-parity-2026-12-10.md.

## Source and license observations

The supplied C++ files describe themselves as independent research implementations based on public algorithm semantics and attribute HooHash lineage to Hoosat Oy and PePe-core developers. The package READMEs say they are research-only, not for mining/submission, and that a downstream source/license audit remains required. No standalone LICENSE file or explicit per-file license grant was present in either ZIP. No Core or OpenLibm implementation source was copied into the packages.

The miner repository has no root LICENSE file and does not assert a repository-wide redistribution license. The existing source manifest marks the exact Core/OpenLibm redistribution review as pending. This import therefore records the supplied research material and its provenance without declaring a new license or changing the existing license gate. The pinned Core and OpenLibm sources used to build the P0 oracle remain external local dependencies.
