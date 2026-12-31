# C++ API

Public headers: `include/sgpk/SgpkArchive.h`, `include/sgpk/SgpkWriter.h` (recommended), and
`include/sgpk/SgpkFormat.h` (compatibility interface); all in namespace `sgpk`.
Requires only the standard library and miniz; does not depend on a Minecraft server.

## Recommended Interface (1.5.0)

### Reading

```cpp
ArchiveReadOptions options;
options.content = Content::Blocks; // loads only palette, grid, and liquids by default
options.integrity = Integrity::OnAccess;
auto opened = Archive::open(path, options);
if (!opened.ok()) { /* opened.error().message */ }
auto archive = std::move(opened).value();

auto view = archive.structure(0); // std::optional<StructureView>
auto blocks = view ? view->blocks() : std::nullopt;
if (blocks) {
    auto error = blocks->visitChunks([](ChunkView const& chunk) {
        // chunk.origin is relative to the structure's minimum corner; cells are ordered as (y*dz+z)*dx+x
        return true;
    });
    // only call when you need the full grid:
    auto grid = blocks->decode(); // Result<DecodedGrid>
    auto own = std::move(grid).value().takeCells();
}
```

- `Content` independently controls Blocks / BlockEntities / Items / Entities; bits that were not requested are `nullopt`.
- `Archive::open` reads only the header, section table, manifest, and explicitly requested metadata; it does not touch packs.
- `Integrity::OnAccess` verifies CRCs when sections are accessed/decoded; `Integrity::Full` verifies all sections at open time.
- `packCacheBytes` sets the upper bound of the LRU cache for decompressed packs; default 8 MiB.
- `openBorrowed(span)` borrows memory; `openOwned(vector)` takes ownership; neither copies the file.
- `StructureInfoView`, `PaletteView`, `ItemView`, etc. use `string_view` / `span`;
  `DecodedGrid` owns the grid and can hand it to a converter without copying via `takeCells()`.
- Errors use `Result<T>` and `Error{code, message, fileOffset, structure, section}`;
  structure index errors are returned as `std::optional`, and unrequested content is distinguished by `nullopt`.

### Writing

```cpp
StructureDescView desc; // name/min/size/palette/edition/sourcePack
StructureInputView input{desc, grid, liquids, blockEntities, containers};
ArchiveWriteOptions options;
options.compression = Compression::Balanced;
auto writer = ArchiveWriter::create(path, options);
auto written = writer.value().writeStructure(input, Encoding::Stream);
auto finished = writer.value().finish(); // atomic replacement; failure does not damage the old file
```

- All inputs are borrowed views and may be freed after the call returns; the writer does not copy the whole grid.
- `Encoding::Stream` writes chunk by chunk with memory independent of file size; `Encoding::Smallest` compares chunked and
  whole-structure encodings (requires the full grid); `Encoding::Flat` forces whole-structure records.
- `Compression::Fast/Balanced/Size` correspond to miniz levels 1/6/9; the old `writeSgpk` always uses `Size`.
- `beginChunkedStructure(desc)` returns a `StructureSink` for writing and committing 16³ chunks;
  it does not accept automatic smallest selection, avoiding keeping the whole structure in the background.
- Writes go to a temporary file in the same directory first; the target is replaced only after `finish` succeeds. An uncommitted `ArchiveWriter` leaves a clear error rather than silently producing a half-written file.

## Compatibility Interface (1.4.0 and Earlier)

The following interfaces are retained and forward to the new read/write implementation, suitable for old callers during migration.

### Data Structures

```cpp
struct StateEntry { std::string key; std::string value; std::uint8_t type{8}; };
struct PaletteItem { std::string name; std::vector<StateEntry> states; };

struct LiquidEntry { std::uint32_t cell{}; std::uint32_t paletteId{}; };

struct BlockEntityInput {
    std::uint64_t cell{};
    std::vector<std::uint8_t> nbt;  // raw NBT bytes; content is up to the caller
};

struct StructureInput {
    std::string name;
    std::int32_t min[3]{};
    std::int32_t size[3]{};
    std::vector<PaletteItem> palette;      // entry 0 should be the default block
    std::vector<std::int32_t> grid;        // -1 = default; x·sizeY·sizeZ + y·sizeZ + z
    std::vector<LiquidEntry> liquids;
    std::vector<BlockEntityInput> blockEntities;
};
```

`StructureInfo` is the structure header returned by the reader (`name`, `min`, `size`, `cells`, `chunks`).

1.2 extensions (optional fields):

```cpp
enum class Edition : std::uint8_t { Unknown = 0, Java = 1, Bedrock = 2 };

struct ItemData {
    std::uint32_t slot{}; std::string id; std::uint16_t count{};
    std::uint16_t damage{0xFFFF}; std::vector<std::uint8_t> data;
};
struct Container { std::uint64_t cell{}; std::vector<ItemData> items; };
```

`StructureInput` adds: `Edition edition`, `std::uint32_t editionVersion`,
`std::string sourcePack`, `std::vector<Container> containers` (if left empty, the output is a 1.1-equivalent file).

## Content Mask

```cpp
enum class ContentMask : std::uint32_t {
    None = 0, Blocks = 1u << 0, BlockEntities = 1u << 1,
    Items = 1u << 2, Entities = 1u << 3,
    Default = Blocks | BlockEntities | Items,
    All = Default | Entities,
};
struct ReadOptions { ContentMask mask{ContentMask::Default}; };
struct WriteOptions { std::size_t packTarget{1u << 20}; ContentMask mask{ContentMask::All}; };
```

Blocks are always read; block entities/items are loaded or saved according to the mask. The old `open(path)` is equivalent to the default mask.

## Writing

```cpp
struct FormatError {
    std::string message;
    bool ok() const noexcept;
};

FormatError writeSgpk(
    std::filesystem::path const& path,
    std::span<StructureInput const> structures,
    WriteOptions const& options = {},
    std::size_t* outBytes = nullptr
);
```

Writes multiple structures at once; the writer handles pack splitting, chunk encoding, whole/chunked selection, and intra-pack deduplication.
`packTarget` is the uncompressed cumulative byte threshold for splitting packs, default 1 MiB; sections disabled by `mask` are not written.

See the "Writing" struct correspondence in the [C ABI reference](api-c.md); on the C++ side, just fill in `StructureInput`.

## Reading

```cpp
class Reader {
public:
    FormatError open(std::filesystem::path const& path, ReadOptions options = {});
    ContentMask contentMask() const noexcept;

    std::size_t structureCount() const noexcept;
    std::size_t packCount() const noexcept;
    StructureInfo structure(std::size_t index) const;
    PaletteItem const* paletteItem(std::size_t structureIndex, std::size_t paletteIndex) const;
    std::size_t liquidCount(std::size_t structureIndex) const noexcept;
    LiquidEntry liquidAt(std::size_t structureIndex, std::size_t index) const noexcept;
    std::size_t blockEntityCount(std::size_t structureIndex) const noexcept;
    BlockEntityView blockEntityAt(std::size_t structureIndex, std::size_t index) const noexcept;

    Edition edition(std::size_t structureIndex) const noexcept;
    std::uint32_t editionVersion(std::size_t structureIndex) const noexcept;
    std::string const& sourcePack(std::size_t structureIndex) const noexcept;
    std::size_t containerCount(std::size_t structureIndex) const noexcept;
    Container const* containerAt(std::size_t structureIndex, std::size_t index) const noexcept;

    FormatError decode(std::size_t index, std::vector<std::int32_t>& grid) const;
};
```

`open` verifies all sections through the new archive layer, and `decode` reads packs per structure; `Reader` serves only as a compatibility adapter, and new code should use `Archive`.

`BlockEntityView`'s `nbt` is a `std::span<std::uint8_t const>` pointing to data internal to the reader.

## Encoding Conventions

The reader/writer share the record encoding (modes 0–7) in `include/sgpk/SgpkChunk.h` and the varint/deflate/CRC32 primitives in
`SgpkDetail.h`; see the [Format specification](format.md) for format details.

## Versions and Limits

- Format major = 1, minor = 2; `kVersionMajor` / `kVersionMinor` are in `SgpkFormat.h`.
- Single-structure palette ≤ 65535 items; chunk record size 1..16; bit-packing width 1..16.
- Single-structure cell count is limited only by 64-bit counters.
