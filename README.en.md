# StructGenPack (SGPK)

[简体中文](README.md) | **English** | [日本語](README.ja.md) | [한국어](README.ko.md)

SGPK is a single-file archive format for **Minecraft schematics and structures**: one file can hold multiple structures, with per-section compression, and the size of a single structure is limited only by 64-bit counts and memory. The project also provides a C++ static library and a stable C ABI that do not depend on a Minecraft server, letting C / C++ / Python / JavaScript / Rust / Go all read and write the same `.sgpk` files.

This project is a **standalone library**: it does not depend on any game server, plugin, or external structure tool. It is released under the **MIT License**, and both the format specification and the implementation are the project's own.

## Examples

Writing a `.sgpk` (C ABI; see the [C ABI reference](docs/en/api-c.md) for the full example):

```c
sgpk_structure_input input = {0};
input.name = "demo";
input.size[0] = 2; input.size[1] = 1; input.size[2] = 2;
input.palette_count = 2;
input.palette = palette;   /* palette[0] must be the default block (air) */
input.grid = grid;         /* x·sizeY·sizeZ + y·sizeZ + z, -1 = default */

const char* error = NULL;
sgpk_writer* writer = sgpk_writer_create("demo.sgpk", &error);
sgpk_writer_add(writer, &input, &error);
sgpk_writer_finish(writer, &error);
sgpk_writer_destroy(writer);
```

Reading (fetch the whole structure at once; step-wise random access is also available):

```c
sgpk_structure_data data;
if (sgpk_load("demo.sgpk", 0, &data, &error) == 0) {
    /* data.info / data.palette / data.grid / data.liquids / data.block_entities */
    sgpk_free_structure(&data);
}
```

## Components

| Part | Contents |
|---|---|
| Format specification | [docs/format.md](docs/en/format.md): file layout, manifest, palette, chunk records, packs and sections |
| C++ library | `include/sgpk/` + `src/` (C++20, depends only on the standard library and miniz) |
| C ABI | `include/sgpk.h`: reading, writing, one-shot loading, content masks, edition/items, auxiliary layers/block entities |
| Multi-language | `reference/`: reference read/write implementations for Python / JavaScript / Rust / Go |
| Prebuilt library | `prebuilt/windows-x64/`: self-contained `sgpk.lib` + headers + checksums |

## Getting Started

- [Building and prebuilt libraries](docs/en/build.md): xmake builds, CMake/MSVC linking, using the prebuilt package
- [Format specification](docs/en/format.md): read this when implementing your own parser or inspecting files
- [C ABI reference](docs/en/api-c.md): all functions, ownership rules, and error handling
- [C++ API](docs/en/api-cpp.md): `writeSgpk` / `Reader` / data structures
- [Multi-language bindings](docs/en/bindings.md): read/write examples for Python / JS / Rust / Go

## On This Site

- **Guides**: [Building](docs/en/build.md) · [Multi-language bindings](docs/en/bindings.md)
- **Reference**: [Format specification](docs/en/format.md) · [C ABI](docs/en/api-c.md) · [C++ API](docs/en/api-cpp.md)
- **Examples**: [examples/sample.sgpk](examples/sample.sgpk) (two structures, including an offset structure)
- **Documentation index**: [docs/README.md](docs/en/README.md)

## Measured Performance (1.5.0)

On the same Windows x64 Release machine (xmake 3.1.1, MSVC), fixed-seed fixtures generate
8,847,360 cells (320×96×288) of terrain and a high-entropy structure; terrain writes use
`packTarget=64 KiB`, the file cache is warm, and each mode runs in a separate process.
The table compares the legacy interface path with the 1.5 interface path:

| Scenario | Legacy interface path | 1.5 interface path |
|---|---:|---:|
| 8M-cell terrain write | 109.9 ms / peak 105.7 MB | 85.1 ms / peak 39.0 MB |
| 4.98 MB high-entropy file open | 31.4 ms | 0.20 ms |
| 8M-cell full-grid decode | 109.7 ms / 77.6 MB | 80.0 ms / 77.6 MB |
| 8M-cell `visitChunks` | - | 45.5 ms / 43.8 MB |

Both terrain writes produce 1770 B. The open-time gap comes from the new `Archive` not
reading or inflating unrequested packs; `visitChunks` avoids allocating the full structure
`int32` grid, with about 33.8 MB lower peak memory than `decode`. Regression: 41 checks in
`sgpk_selftest` and 28 in `sgpk_cabi_test`, all passing. Benchmark source: `tests/sgpk_bench.cpp`.
See [1.5 implementation and benchmark results](docs/en/design/api-performance-results.md) for
the full environment, method, and verification boundaries.

## Why Use SGPK (Compared to `.mcstructure` / `.litematic`)

SGPK is not "just another NBT structure file"; it is a container format designed for **schematic libraries, conversion tools, and cross-language services**. The comparison below goes item by item by format mechanism; `.mcstructure` is the format used by Bedrock's structure block and structure command, and `.litematic` is the Java schematic archive format.

### Overview

| Dimension | SGPK | `.mcstructure` | `.litematic` |
|---|---|---|---|
| Target editions | Java / Bedrock (per-structure `edition` section) | Bedrock only | Java only |
| File organization | Single file with **multiple structures** + per-structure metadata | Single structure | Single schematic, multiple regions |
| Compression | Independent raw deflate per pack + per-chunk record mode selection | Uncompressed NBT | Whole-file gzip |
| Random access | Manifest records chunk bitmap / pack offsets; decoded per structure | Must parse the whole NBT | Must decompress and parse the whole NBT |
| Integrity | Header CRC + per-section CRC32 | No built-in section-level checks | Whole-file gzip CRC |
| Structure size | 64-bit cell count, limited only by memory | Limited by the structure-block save limit (on the order of 64×256×64) | Limited by the Java heap and whole-file parsing |
| Block entities / items | Raw BE NBT + optional structured `items` section | `block_position_data` | `TileEntities` |
| Liquids | Separate auxiliary layer section (type 6) | Second layer of `block_indices` | Block states (e.g. `waterlogged`) |
| Calling interface | Stable C ABI + C++ library + multi-language reference implementations | Parse NBT yourself | Parse NBT yourself |
| Specification / license | Independent specification and implementation, MIT | Bedrock internal format, community documentation | Java community structure format |

### 1. Single File, Multiple Structures, Per-Structure Metadata

`.mcstructure` is Bedrock's native structure data and is subject to export limits in structure blocks; although `.litematic` can contain multiple regions, they still belong to the same schematic and have no per-file layer for independent version dialect/items/block entities.

SGPK's manifest records `name` / `min` / `size` / `cells` / `flags` / chunk index per structure; since 1.2 it also has per-structure `edition` (Java/Bedrock), `editionVersion`, and source pack name. One file can enclose independent structures at the same time; the reader decodes per structure without needing to care about other structures' blocks or auxiliary data.

### 2. Compression: Chunked Deflate + Data-Dependent Modes

- `.mcstructure` is **uncompressed NBT**: each cell stores a 32-bit integer palette index, and size grows linearly with the cell count.
- `.litematic` is **whole-file gzip**: all regions' NBT must be decoded before compression; the compression ratio depends on gzip's ability to match patterns across the whole byte stream.
- The SGPK writer automatically splits packs by uncompressed byte count (default 1 MiB), with **independent raw deflate per pack**; within a pack, 16³ chunks are chosen based on data shape: uniform, local palette bit-packing, linear RLE, columnar RLE, intra-pack references, sparse list, global palette bit-packing, plus a structure-level whole-structure bit-packed fallback.

Therefore, for repetitive, sparse, thin-slice, and layered structures SGPK is usually smaller than whole-file gzip; for high-entropy data it is ultimately still deflate-class compression and at best on par with gzip; the format does not guarantee a smaller size.

### 3. Finer-Grained Integrity Checking

`.mcstructure`'s NBT has no section-level checks; `.litematic` only has gzip's own whole-file CRC, so any single corrupted byte typically fails the whole file.

SGPK records a CRC32 in the header (the first 60 bytes), and each section-table entry records a **CRC32 of that section's stored bytes**; after decompression the raw length is also checked. Corruption can be localized to a specific section, so tools can report/skip only the bad section instead of treating the whole file as unusable; the reader also rejects abnormally expanding compressed data to prevent compression bombs.

### 4. Random Access and Content Masks

`.mcstructure` / `.litematic` are both "an entire NBT tree": to read any single block you must first read the whole file (and gunzip stream) and build the NBT tree.

SGPK's format is designed for per-structure/per-chunk addressing:

- The manifest records which 16³ chunks each structure has, which pack they belong to, and the offset within the pack;
- Each pack is compressed independently, and a structure can span packs;
- Read masks (`SGPK_CONTENT_BLOCKS` / `BLOCK_ENTITIES` / `ITEMS`) let callers load only blocks without parsing block entities or container items;
- Decoding happens per structure, with no need to build a full NBT tree first.

The current 1.5 `Archive` reader reads only the header, section table, manifest, and explicitly requested metadata; packs are read, verified, and LRU-cached when chunks are accessed. `visitChunks` can consume 16³ chunks one at a time without producing a full grid; `decode` materializes only when explicitly requested. Flat (mode 5) records are the format-level exception and must be decompressed in full before slicing.

### 5. Version Dialects and Content Layering

Bedrock format can only express Bedrock blocks; Java format can only express Java blocks. Cross-version conversion usually requires an external tool to parse NBT first, then rebuild via a mapping table.

SGPK puts version information in a per-structure `edition` section and stores separately:

- block palette + grid (both editions normalized to "namespace ID + states");
- raw block-entity NBT (type 7, byte order and structure interpreted by edition);
- optional structured container-item section (type 9: slot / item ID / count / damage / extra NBT);
- separate liquid auxiliary layer (type 6).

This lets Java ↔ Bedrock conversion work on "one common structure model" instead of translating back and forth between two NBT dialects. SGPK itself does not maintain mapping tables; conversion is the responsibility of separate projects; but the format already preserves the information needed for conversion.

### 6. Scale: Not "Structure Block" Scale

`.mcstructure` is bounded by the structure-block save limit (commonly on the order of 64×256×64), although its plugins allow saving larger ranges, and the same absence of compression still causes linear growth; `.litematic` can be larger, but every operation requires whole-file decompression/NBT parsing, so memory and parse time become bottlenecks at scale.

SGPK's per-structure cell count is a 64-bit counter, chunk records carry clipped dimensions, and a single file can hold multiple structures; chunked/sparse/bit-packed modes keep "large but empty" or "highly repetitive" structures from degenerating into one 32-bit integer per cell. How large it can actually get depends only on memory and compressed size, not a fixed 64×256×64.

### 7. Independent Specification, Stable C ABI, Cross-Language

`.mcstructure` / `.litematic` have no stable read/write API for third-party libraries: every tool has to implement NBT parsing and format details itself, patching separately whenever the version changes.

SGPK ships with:

- the [format specification](docs/en/format.md) (the single authority; does not depend on any mod's source code);
- a stable C ABI (`include/sgpk.h`) + C++ library (`include/sgpk/`);
- Python / JS / Rust / Go reference implementations;
- clear compatibility rules for every section and every mode; new content is released as optional sections that older readers can ignore.

For plugins/tools outside this project, the integration cost is "link one static library" rather than "write NBT structure parsing again".

### 8. Extensibility

SGPK's 1.x rule is: keep the major version unchanged and only add optional sections; readers must accept higher minors and ignore unknown sections. The 1.2 `edition` / `items` were added this way: old readers can still read blocks, new readers can use the new content as needed; a writer that does not emit the new sections produces output equivalent to an older-version file.

`.mcstructure` fields are determined by the Bedrock version, `.litematic` by the Java-side structure version; third parties cannot extend them without affecting existing tools.

### 9. Real-World Behavior

SGPK does not win in every scenario:

- If the goal is "load directly in a structure block in-game", `.mcstructure` is the native choice;
- If you only use `.litematic` on the Java side, it is the ready-made choice;
- SGPK needs converters/tools to interoperate with these two ecosystems;
- On high-entropy data SGPK's compression ratio will not significantly exceed generic gzip;
- Raw block-entity NBT is not portable across versions; cross-version still needs a conversion layer;
- Flat (mode 5) records cannot be decompressed partially; other records can be read per chunk, and the `Stream` writer will not produce flat records.

**Scenarios that suit SGPK**: large schematic/structure libraries, single-file multi-structure needs, cross-language toolchains, Java↔Bedrock conversion pipelines, and hosts that need section-level verification and a stable C ABI (plugins/servers/desktop tools).

## Design Highlights

- **Single file, multiple packs**: the writer splits packs automatically by uncompressed byte count (default 1 MiB), each pack with its own CRC; the manifest records the pack and offset for each chunk, and chunk records are decoded on demand.
- **Chunking + structure-level fallback**: default 16³ chunk records (with clipped dimensions `dx,dy,dz`, supporting uniform / bit-packed / RLE / columnar RLE / sparse / global palette modes); for smaller structures it also compares "whole-structure bit-packing" and picks whichever is smaller after compression.
- **Scale**: the per-structure cell count is limited only by 64-bit counters; there is no fixed structure volume limit.
- **Compression ratio is data-dependent**: repetitive / sparse / thin-slice data is usually better than `.litematic`, high-entropy data is at best equal; the library makes no absolute promise.
- **Cross-language consistency**: format details are written only in the specification; the implementations under `reference/` and the C++ writer can read/write each other; sample files are in `examples/`.
- **1.2 optional extensions**: version dialect (Java / Bedrock) and structured container-item storage; when the new sections are not written, output is equivalent to 1.1, and old readers can read blocks by ignoring the new sections.
- **Content selection**: the C ABI / C++ provide read/write masks (blocks only, with block entities, with container items, all); content that is not needed is not parsed / not kept resident / not written.

## Join Us

- You can join our QQ group 1139160562 to talk with us, or submit a PR.

## License

MIT License, see [LICENSE](LICENSE). The bundled miniz (raw deflate / inflate / CRC32) is public domain / Unlicense, see [prebuilt/windows-x64/THIRD_PARTY_NOTICES.md](prebuilt/windows-x64/THIRD_PARTY_NOTICES.md).

This project does not include or link any external project code; the library itself depends only on the standard library and miniz.
