# C++ API

公共头：`include/sgpk/SgpkFormat.h`（命名空间 `sgpk`）。
只需要标准库与 miniz，不依赖 Minecraft 服务端。

## 数据结构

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

`open` 会读取整文件、校验 header 与段 CRC、解压各段并解析 manifest/调色板；
`decode` 才真正解区块记录，因此可以只取需要的结构。

`BlockEntityView` 的 `nbt` 是 `std::span<std::uint8_t const>`，指向 reader 内部数据。

## 编码约定

读端/写端共享 `include/sgpk/SgpkChunk.h` 中的记录编码（模式 0–7）与 `SgpkDetail.h`
中的 varint/deflate/CRC32 原语；格式细节见 [格式规范](format.md)。

## 版本与限制

- 格式 major = 1、minor = 2；`kVersionMajor` / `kVersionMinor` 在 `SgpkFormat.h`。
- 单结构调色板 ≤ 65535 项；区块记录尺寸 1..16；位打包宽度 1..16。
- 单结构格数只受 64 位计数限制。
