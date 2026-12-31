# C++ API

公共头：`include/sgpk/SgpkArchive.h`、`include/sgpk/SgpkWriter.h`（推荐）与
`include/sgpk/SgpkFormat.h`（兼容接口），命名空间均为 `sgpk`。
只需要标准库与 miniz，不依赖 Minecraft 服务端。

## 推荐接口（1.5.0）

### 读取

```cpp
ArchiveReadOptions options;
options.content = Content::Blocks; // 默认只加载调色板、网格和液体
options.integrity = Integrity::OnAccess;
auto opened = Archive::open(path, options);
if (!opened.ok()) { /* opened.error().message */ }
auto archive = std::move(opened).value();

auto view = archive.structure(0); // std::optional<StructureView>
auto blocks = view ? view->blocks() : std::nullopt;
if (blocks) {
    auto error = blocks->visitChunks([](ChunkView const& chunk) {
        // chunk.origin 相对结构最小角，cells 按 (y*dz+z)*dx+x 排列
        return true;
    });
    // 需要完整网格时才调用：
    auto grid = blocks->decode(); // Result<DecodedGrid>
    auto own = std::move(grid).value().takeCells();
}
```

- `Content` 独立控制 Blocks / BlockEntities / Items / Entities；未请求的位为 `nullopt`。
- `Archive::open` 只读 header、段表、manifest 和显式请求的元数据，不触碰 pack。
- `Integrity::OnAccess` 在访问段/解码时校验 CRC；`Integrity::Full` 在打开时校验全部段。
- `packCacheBytes` 控制解压 pack 的 LRU 缓存上限，默认 8 MiB。
- `openBorrowed(span)` 借用内存，`openOwned(vector)` 接管内存；两者都不复制文件。
- `StructureInfoView`、`PaletteView`、`ItemView` 等使用 `string_view` / `span`；
  `DecodedGrid` 拥有网格，并可经 `takeCells()` 无复制移交给转换器。
- 错误使用 `Result<T>` 与 `Error{code, message, fileOffset, structure, section}`；
  结构下标错误用 `std::optional` 返回，未请求内容用 `nullopt` 区分。

### 写入

```cpp
StructureDescView desc; // name/min/size/palette/edition/sourcePack
StructureInputView input{desc, grid, liquids, blockEntities, containers};
ArchiveWriteOptions options;
options.compression = Compression::Balanced;
auto writer = ArchiveWriter::create(path, options);
auto written = writer.value().writeStructure(input, Encoding::Stream);
auto finished = writer.value().finish(); // 原子替换，失败不破坏旧文件
```

- 输入全部是借用视图，调用返回后即可释放；writer 不复制整网格。
- `Encoding::Stream` 逐区块写入且内存与文件大小无关；`Encoding::Smallest` 比较分块与
  整条编码（需要完整网格）；`Encoding::Flat` 强制整条记录。
- `Compression::Fast/Balanced/Size` 对应 miniz 1/6/9 档；旧 `writeSgpk` 固定使用 `Size`。
- `beginChunkedStructure(desc)` 返回 `StructureSink`，可逐 16³ 区块写入并提交；
  它不接受自动选小，避免在后台保留整结构。
- 写入先落到同目录临时文件；`finish` 成功后才替换目标。`ArchiveWriter` 未提交时会留下
  明确错误，不能静默生成半文件。

## 兼容接口（1.4.0 及以前）

以下接口继续保留并转调新读写实现，适合旧调用方迁移期间使用。

### 数据结构

```cpp
struct StateEntry { std::string key; std::string value; std::uint8_t type{8}; };
struct PaletteItem { std::string name; std::vector<StateEntry> states; };

struct LiquidEntry { std::uint32_t cell{}; std::uint32_t paletteId{}; };

struct BlockEntityInput {
    std::uint64_t cell{};
    std::vector<std::uint8_t> nbt;  // 原始 NBT 字节，内容由调用方决定
};

struct StructureInput {
    std::string name;
    std::int32_t min[3]{};
    std::int32_t size[3]{};
    std::vector<PaletteItem> palette;      // 0 号应为默认方块
    std::vector<std::int32_t> grid;        // -1 = 默认；x·sizeY·sizeZ + y·sizeZ + z
    std::vector<LiquidEntry> liquids;
    std::vector<BlockEntityInput> blockEntities;
};
```

`StructureInfo` 是读取端返回的结构头（`name`、`min`、`size`、`cells`、`chunks`）。

1.2 扩展（可选字段）：

```cpp
enum class Edition : std::uint8_t { Unknown = 0, Java = 1, Bedrock = 2 };

struct ItemData {
    std::uint32_t slot{}; std::string id; std::uint16_t count{};
    std::uint16_t damage{0xFFFF}; std::vector<std::uint8_t> data;
};
struct Container { std::uint64_t cell{}; std::vector<ItemData> items; };
```

`StructureInput` 新增：`Edition edition`、`std::uint32_t editionVersion`、
`std::string sourcePack`、`std::vector<Container> containers`（不填则输出 1.1 等价文件）。

## 内容掩码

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

方块始终读取；方块实体/物品按掩码加载或保存。旧 `open(path)` 等价于默认掩码。

## 写入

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

一次写入多个结构；写端负责分包、区块编码、整条/分块取舍与包内去重。
`packTarget` 是未压缩累计字节的切包阈值，默认 1 MiB；`mask` 关闭的段不会写入。

示例见 [C ABI 参考](api-c.md) 的「写入」结构体对应关系，C++ 侧直接填 `StructureInput` 即可。

## 读取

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

`open` 通过新归档层校验全部段，`decode` 按结构读取 pack；`Reader` 只作为兼容适配器，
新代码应使用 `Archive`。

`BlockEntityView` 的 `nbt` 是 `std::span<std::uint8_t const>`，指向 reader 内部数据。

## 编码约定

读端/写端共享 `include/sgpk/SgpkChunk.h` 中的记录编码（模式 0–7）与 `SgpkDetail.h`
中的 varint/deflate/CRC32 原语；格式细节见 [格式规范](format.md)。

## 版本与限制

- 格式 major = 1、minor = 2；`kVersionMajor` / `kVersionMinor` 在 `SgpkFormat.h`。
- 单结构调色板 ≤ 65535 项；区块记录尺寸 1..16；位打包宽度 1..16。
- 单结构格数只受 64 位计数限制。
