# SGPK 1.5 Interface and Performance Implementation Results

[简体中文](../../README.md) | **English** | [日本語](../../ja/README.md) | [한국어](../../ko/README.md)

> Date: 2026-12-31. Environment: Windows x64, xmake 3.1.1, MSVC toolchain, Release.
> Regression programs: `tests/sgpk_selftest.cpp`, `tests/sgpk_c_abi_test.cpp`,
> `tests/sgpk_fixtures_test.cpp`. Real samples: `tests/fixtures/real/`.

## Completed Work

- C++ `Archive`: section-wise reading, per-pack decompression, bounded LRU cache, `visitChunks` consuming 16³ chunks one at a time,
  explicit materialization via `decode`, `Result` errors, opening from borrowed/owned memory.
- C++ `ArchiveWriter`: borrowed-view input, atomic replacement via temporary file, `Stream/Smallest/Flat`,
  `StructureSink` chunk-by-chunk writing, temporary sections created on demand.
- C ABI v2: `sgpk_archive_*` and `sgpk_archive_writer_*`, versioned requests, error output parameters,
  contiguous views, and chunk callbacks.
- Legacy C/C++ interfaces retained: `Reader` and `writeSgpk` forward to the new implementation; legacy C ABI symbols are unchanged.
- The format is still 1.2; the `.sgpk` byte layout was not modified; `Size + Smallest` is byte-for-byte identical to the old writer.

## Regression Results

```text
sgpk_selftest.exe:   41 checks, 0 failures
sgpk_cabi_test.exe:  28 checks, 0 failures
sgpk_fixtures_test.exe: 25 checks, 0 failures
```

Coverage: byte-for-byte agreement of old and new writers, lazy opening, content bits, in-memory archives, Stream/Flat, the chunk writer,
deferred error reporting for corrupted sections, immediate error reporting with `Full`, an uncommitted writer not damaging an existing target file, and C ABI v2.

## Real-Sample Comparison (`.litematic` / `.sgpk` / `.mcstructure`)

Five real `.litematic` samples, totaling 68,245,858 cells and 1,805,948 non-air blocks. Same machine, Windows x64
Release, warm file cache, each metric repeated 3 times and averaged. Only the block layer is converted; block entities, entities, items,
and file descriptions are not included; one `.litematic` region is written as one SGPK structure. `.mcstructure` can store only a
single structure, so multi-region samples are written as one file per region.

Size (bytes):

| Sample | Cells | Source `.litematic` | Re-encoded `.litematic` (blocks only) | `.sgpk` | `.mcstructure` |
|---|---:|---:|---:|---:|---:|
| 末地大厅-天狼星空间站 | 22106644 | 412883 | 405243 | 179665 | 88504276 |
| 「束星港」-+无刷沙机版 | 37922586 | 830305 | 805525 | 434134 | 151775377 |
| Grandcypher | 5899188 | 552595 | 562871 | 466749 | 24621440 |
| 霜冠王城-Java-1.20.1 | 2260992 | 88885 | 87160 | 62353 | 9050696 |
| 220种全自动分类物品 | 56448 | 38266 | 4379 | 3874 | 239552 |

Read (ms, parse/open + decode/traverse):

| Sample | `.litematic` | `.sgpk` | `.mcstructure` |
|---|---:|---:|---:|
| 末地大厅-天狼星空间站 | 185.5 | 42.1 | N/A |
| 「束星港」-+无刷沙机版 | 328.3 | 70.2 | N/A |
| Grandcypher | 97.1 | 19.5 | 2654.3 |
| 霜冠王城-Java-1.20.1 | 16.7 | 6.2 | 1315.9 |
| 220种全自动分类物品 | 33.1 | 0.41 | 32.4 |

Write (ms, including output file writes; multi-region samples are the sum per region):

| Sample | `.litematic` | `.sgpk` | `.mcstructure` |
|---|---:|---:|---:|
| 末地大厅-天狼星空间站 | 525.6 | 172.5 | 13543.8 |
| 「束星港」-+无刷沙机版 | 923.6 | 319.8 | 24280.1 |
| Grandcypher | 273.2 | 212.1 | 3246.9 |
| 霜冠王城-Java-1.20.1 | 70.7 | 43.2 | 1395.2 |
| 220种全自动分类物品 | 3.04 | 6.39 | 35.8 |

The two samples with more than 16 million cells trigger the NBT list element limit in the current reference `.mcstructure` reader,
so their read time is recorded as N/A; their `.mcstructure` files were written successfully and are included in the size/write tables. The original
`.litematic` is the user's file as-is and may contain data beyond the block layer; the re-encoded `.litematic` and `.sgpk`
columns are used for a same-block-layer comparison.
For multi-region samples, the `.litematic` rebuild/write time is the sum of per-region files, while `.sgpk` stays a single multi-structure file.

Fixtures and SHA-256 are in [tests/fixtures/real/README.md](../../../tests/fixtures/real/README.md).

## Known Verification Boundaries

- The standalone build, linking, and regressions in this repository are complete; no cross-project integration build was performed.
- The real-sample comparison covers only the block layer; block entities, entities, items, and file-level metadata are not within the conversion scope.
- Benchmarks are single-machine warm-cache results and do not represent absolute timings on all disks, antivirus software, and concurrent loads.
