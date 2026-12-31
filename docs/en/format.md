# SGPK Format Specification (1.2)

SGPK is a single-file, randomly accessible schematic/structure archive format: one file can enclose multiple structures;
each structure consists of several "packs", and the interior of a structure is encoded in 16³ chunk records, so readers can decode only the parts they need.

This specification is the sole authority. The reference implementation is in `src/`; implementations in other languages are in `reference/`.

## 1. Basic Conventions

- All integers are **little-endian**.
- No floating point is used; coordinates/dimensions are signed 32-bit, and cell counts/counters use unsigned 64-bit or varint.
- `varint`: LEB128 unsigned variable-length integer (same as protobuf, at most 10 bytes).
- `shortstring`: `u16` byte length + UTF-8 bytes.
- CRC32: zlib polynomial (IEEE), computed over the **compressed stored bytes**.
- Compression: raw deflate (RFC 1951, no zlib header/trailer, windowBits = -15).
- Structure linear index (`cell`): `x · sizeY · sizeZ + y · sizeZ + z`, with `x` slowest and `z` fastest.
- Collection order: the structure order in the manifest is the structure index order.

## 2. File Layout

```text
┌─────────────────────────────┐
│ header (64 B)               │
├─────────────────────────────┤
│ section table (40 B × N)    │
├─────────────────────────────┤
│ section data (each deflated)│
└─────────────────────────────┘
```

The 64-byte header:

| Offset | Size | Field | Notes |
|---:|---:|---|---|
| 0 | 4 | magic | `SGPK` |
| 4 | 2 | major | currently `1` |
| 6 | 2 | minor | currently `2` |
| 8 | 4 | headerSize | fixed 64 |
| 12 | 4 | flags | reserved, 0 |
| 16 | 8 | fileSize | total file size in bytes |
| 24 | 4 | sectionCount | number of section table entries |
| 28 | 4 | reserved | 0 |
| 32 | 8 | manifestOffset | offset of the manifest section data (informational) |
| 40 | 8 | manifestSize | raw size of the manifest section (informational) |
| 48 | 4 | headerCrc | CRC32 of the first 60 bytes (with this field set to 0) |
| 52 | 4 | reserved | 0 |
| 56 | 8 | reserved2 | 0 |

Readers must verify magic, major, headerSize, fileSize == actual size, and headerCrc; other fields may be ignored.

## 3. Section Table

Each entry is 40 bytes:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 4 | type |
| 4 | 4 | flags (0) |
| 8 | 8 | offset |
| 16 | 8 | storedSize (after compression) |
| 24 | 8 | rawSize (after decompression) |
| 32 | 4 | crc32 (over stored bytes) |
| 36 | 4 | reserved (0) |

Section types:

| type | Name | Contents |
|---:|---|---|
| 1 | manifest | structure directory and chunk index |
| 2 | palette | palette of each structure |
| 4 | pack | byte stream of chunk records/whole-structure records; multiple sections allowed |
| 6 | liquid | auxiliary layer (water/lava), optional |
| 7 | blockEntity | raw block-entity NBT, optional |
| 8 | edition | version dialect (Java/Bedrock) and source, optional |
| 9 | items | structured list of container items, optional |

Readers collect type 4 sections in section-table order as pack 0, 1, 2…; the pack index in the manifest follows this order.
When the liquid / blockEntity / edition / items sections are absent, the corresponding data is treated as empty (Unknown / no items).

## 4. manifest (type 1)

```text
u16 major           // 1
u16 minor           // 1
u16 structureCount
per structure:
    shortstring name
    i32 min[3]
    i32 size[3]
    u64 cells        // non-default cell count
    u8  flags        // bit0 = whole-structure mode
    u32 chunkCount   // chunk count in chunked mode; write 0 in whole-structure mode
    if flags bit0 == 0:
        u8  bitmap[ceil(gx*gy*gz/8)]
        refs...
    else:
        varint packId
        varint offset
```

The chunk grid is derived from `min`/`size` (`floorDiv16` rounds down):

```text
 cx0 = floor16(min.x)             cx1 = floor16(min.x + size.x - 1)
 gy/gz likewise, gx = cx1 - cx0 + 1
```

Setting bit `bit` of the **bitmap** to 1 means that chunk exists; the bit order is:

```text
 bit = ((cy - cy0) * gz + (cz - cz0)) * gx + (cx - cx0)
```

LSB first within a byte (`bitmap[bit/8] & (1 << (bit%8))`).

**Chunk references** (written one by one in increasing bit order):

```text
varint packDelta
varint offsetField
```

The reader maintains `previousPack` / `previousOffset` (both 0 at the start of a structure):

- `packDelta == 0`: `pack = previousPack`, `offset = previousOffset + offsetField`
- `packDelta != 0`: `pack = previousPack + packDelta`, `offset = offsetField` (absolute offset within the pack)

**Whole-structure mode** (flags bit0 = 1): `packId` is the absolute pack index, and `offset` is the absolute offset within the pack,
pointing to one mode 5 record.

The manifest's `chunkCount` must equal the number of 1 bits in the bitmap (0 for whole-structure mode).

## 5. palette (type 2)

In structure order, for each structure:

```text
u32 itemCount
per item:
    varint commonPrefixLen
    varint suffixLen
    u8 suffix[suffixLen]      // bytes after the common prefix with the previous serialized entry
```

Entry serialized content (i.e. the full bytes the suffix points into):

```text
shortstring blockName
u16 stateCount
per state:
    shortstring key
    u8 type          // 1=Byte 3=Int 8=String (NBT type numbers)
    shortstring value
```

Palette item 0 must be the default block (usually `minecraft:air`); `-1` in the grid maps back to it when read.
The maximum number of palette items per structure is 65535.

## 6. Chunk Records (Within a Pack)

Each record header:

```text
u8 mode
u8 dx
u8 dy
u8 dz
```

`dx,dy,dz` are the clipped dimensions of the intersection of this record with the structure (1..16); only `dx*dy*dz` cells are encoded.
The in-cell order is `(y*dz + z)*dx + x` (y slowest, x fastest).

| mode | Name | Payload |
|---:|---|---|
| 0 | Uniform | `u32 globalPaletteId` |
| 1 | Local palette bit-packing | `u16 count`, `varint globalId[count]`, `u8 width`, bit-packed |
| 2 | Linear RLE | `(varint run, varint localIndex)*` |
| 3 | Columnar RLE | Traverse in `z`, `x` order; each column `(varint run, varint localIndex)` covers y |
| 4 | Intra-pack reference | `varint offset` (points to an earlier inline record in the same pack) |
| 6 | Sparse list | `u16 count`, `(varint cellIndex, varint globalId)*` |
| 7 | Global palette bit-packing | `u8 width`, bit-packed |

Bit-packing (modes 1/5/7) is LSB first throughout: take `width` bits starting from the low bits, and write a byte each time 8 bits are full.

Mode 1 `width = ceil(log2(count))`; mode 7 `width = ceil(log2(palette item count))`.

## 7. Whole-Structure Record (mode 5)

Structure-level fallback: no chunking; bit-pack the entire volume in linear order.

```text
u8 mode = 5
u8 width = ceil(log2(palette item count))
bit-packed bytes        // size.x*size.y*size.z values in total
```

Value 0 means the default block; the rest are global palette indices.

## 8. Packs and Chunking

- Each pack is one contiguous run of bytes, with chunk records arranged sequentially in the manifest's bit order.
- The writer starts a new pack when the accumulated uncompressed bytes reach `packTarget` (default 1 MiB); the point of splitting does not affect the reader.
- The same structure can span multiple packs; different structures can share one pack.
- A mode 4 reference can only point to an **earlier** record within the **same pack**.

## 9. Auxiliary Layer (type 6) and Block Entities (type 7)

Both sections are in structure order; structures with no data write a count of 0.

Auxiliary layer:

```text
u32 count
per entry:
    varint cell
    varint paletteId
```

Block entities:

```text
u32 count
per entry:
    varint cell
    varint nbtLen
    u8 nbt[nbtLen]
```

An out-of-range `cell` or a `paletteId` beyond the palette is treated as file corruption.

## 10. Version Dialect (type 8)

Optional section, in structure order, per structure:

```text
u8  edition          // 0=unknown, 1=java, 2=bedrock
u8  flags            // bit0=with editionVersion; bit1=with sourcePack
if flags & 1:
    u32 editionVersion
if flags & 2:
    shortstring sourcePack
```

- A missing section = all structures have `edition=unknown`.
- `editionVersion`: Java writes `MinecraftDataVersion` (e.g. 4790); Bedrock writes the block palette's `version`
  (e.g. 18168865). Used to select mapping tables and interpret extra item data.
- `sourcePack`: addon/mod pack name; only a source marker; the target is not required to have a pack with the same name installed.
- This section does not change palette semantics; the reader interprets block IDs/states and block-entity NBT according to edition.

## 11. Container Items (type 9)

Optional section, in structure order; records only items inside container blocks:

```text
per structure:
    u32 containerCount
    per container:
        varint cell          // structure linear index
        u32    itemCount
        per item:
            varint slot      // 0xFFFF = no slot
            shortstring itemId
            u16 count
            u16 damage       // 0xFFFF = unknown/not applicable
            varint dataLen
            u8 data[dataLen] // edition-native extra item NBT
```

- The byte format of `data` is determined by `edition + editionVersion` (Java big-endian NBT, Bedrock little-endian NBT).
- This section is a structured view parallel to the block-entity section (type 7); it is not required to match the raw BE NBT byte for byte.
- The reader prefers the items section; when it is absent, the reader may parse BE NBT itself, but the format library does not provide a generic NBT interpreter.
- An out-of-range `cell` is treated as file corruption.

## 12. Writer Strategy (Not Mandatory)

The specification constrains only the byte format; it does not mandate encoding choices. The current choices in the C++/reference implementations are:

- When the structure volume is ≤ 2,000,000 cells and the palette has ≤ 1024 items, both "chunked" and "whole-structure" encodings are computed,
  and the smaller deflated size is chosen; for larger volumes, the raw whole-structure size is used as a proxy estimate to avoid paying compression cost for a candidate that is bound to lose.
- When the palette has > 1024 items, no whole-structure comparison is made (per-cell bit width too high).
- Bit-packing within chunks is always generated; RLE/columnar RLE/sparse/global bit-packing are tried heuristically, and the smallest is chosen.
- Identical records within a pack are deduplicated with mode 4 references.

Readers must not rely on the above choices; they can only interpret via the record header.

## 13. Scale and Limits

| Item | Limit |
|---|---|
| Structures per file | `u16` (manifest) |
| Structure volume | Limited by 64-bit counters; practically constrained by memory |
| Structure palette | 65535 items |
| Chunk size | 1..16 (clipped to structure bounds) |
| Bit-packing width | 1..16 |
| Compression bomb protection | Compare the section rawSize with the decompression result |

## 14. Version History

- **1.0**: header/section table/manifest/palette/uniform-bit-packed-RLE-columnar RLE/intra-pack references/multiple packs.
- **1.1**: chunk records carry clipped dimensions `dx,dy,dz`; structure-level whole-structure mode (mode 5); sparse (6) and global bit-packing (7);
  auxiliary layer section (6) and block-entity section (7).
- **1.2**: new optional sections `edition` (8, version dialect) and `items` (9, container items);
  the original header/manifest/palette/pack/chunk-record format is unchanged.

Compatibility rules:

- The major version is increased only for **breaking changes**; readers reject only different major versions.
- Minor versions only add extensions: new optional sections or new modes. Readers **must accept higher minors**,
  ignore unknown section types, and must not reject a file because the minor is higher.
- The byte format of manifest, palette, pack, and existing chunk modes remains stable; new capabilities are enabled by the presence of sections,
  not by version numbers used as feature switches.
