# SGPK 1.5 Interface and Performance Implementation Results

> Date: 2026-12-31. Environment: Windows x64, xmake 3.1.1, MSVC toolchain, Release.
> Benchmark program: `tests/sgpk_bench.cpp`; regression programs: `tests/sgpk_selftest.cpp`,
> `tests/sgpk_c_abi_test.cpp`.

## Completed Work

- C++ `Archive`: section-wise reading, per-pack decompression, bounded LRU cache, `visitChunks` consuming 16³ chunks,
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
```

Coverage: byte-for-byte agreement of old and new writers, lazy opening, content bits, in-memory archives, Stream/Flat, the chunk writer,
deferred error reporting for corrupted sections, immediate error reporting with `Full`, an uncommitted writer not damaging an existing target file, and C ABI v2.

## Benchmark Results (Warm File Cache, Single-Process Mode)

Fixed-seed generation of 8,847,360 cells (320×96×288) of terrain and a high-entropy structure; the terrain writer uses `packTarget=64 KiB`.
Each run is an independent process, and the numbers are the output of the corresponding mode.

| Scenario | Old path | New path |
|---|---:|---:|
| Terrain write | 109.9 ms / peak 105.7 MB | 85.1 ms / peak 39.0 MB |
| High-entropy 4.98 MB file open | 31.4 ms | 0.20 ms |
| High-entropy 8M-cell full-grid decode | 109.7 ms / 77.6 MB | 80.0 ms / 77.6 MB |
| High-entropy `visitChunks` | - | 45.5 ms / 43.8 MB |

Terrain writes produce a 1770 B file on both paths. The high-entropy file-open gap comes from this: the old `open` reads and decompresses all packs,
while the new `open` reads only metadata such as the manifest/palette/liquids. `visitChunks` reduces peak memory by about 33.8 MB compared with full-grid decoding.

## Known Verification Boundaries

- The standalone build, linking, and regressions in this repository are complete; no cross-project integration build was performed.
- Relative timing thresholds are only valid for same-machine version comparisons and are not part of interface-correctness regression.
- Benchmarks are single-machine warm-cache results and do not represent absolute timings on all disks, antivirus software, and concurrent loads.
