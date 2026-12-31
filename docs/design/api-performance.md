# SGPK 调用接口与读写性能优化设计

> 状态：已实施（SGPK 1.5.0）。实际接口以 `include/sgpk/SgpkArchive.h`、
> `include/sgpk/SgpkWriter.h`、`include/sgpk.h` 为准；本文保留设计依据与验收约束。

## 1. 结论

当前问题不是压缩算法慢，而是**接口迫使调用方按物理存储细节工作，实现又把整个文件
复制、解压、再复制了多遍**。优化分两层同时做：

1. 调用接口改为“打开归档 → 取结构视图 → 按需物化”的三段式；默认只取方块，
   方块实体和物品必须显式请求。
2. 读端改为按段读取、按 pack 解压且有界缓存；写端改为逐区块编码并直接流入临时文件。
   整网格 `int32` 只在调用方明确要求时生成，放置/转换路径可以逐 16³ 区块消费。

文件格式已经记录 manifest、每个区块的 pack/offset 和独立压缩的 pack，**不需要升级格式**。
现有 C ABI 符号全部保留；新接口以新增 C++ 类型和新增 C 符号的方式落地。

## 2. 现状：接口为什么难用

| 问题 | 代码证据 | 对调用方的后果 |
|---|---|---|
| 元数据是索引式 getter，没有范围/视图 | `Reader::paletteItem`、`liquidAt`、`blockEntityAt` 一次取一项 | 调用方反复计数、逐项调用，还要自己拼装容器 |
| 越界不报错，返回空对象/0 | `Reader::structure`、`paletteItem` 等都静默返回默认值 | 下标错误和“合法但为空”无法区分 |
| 读文件与解码绑定，没有可复用的归档对象 | `sgpk_load(path, index, ...)` 每次重新打开；C++ `Reader::open` 后还要单独 `decode` | 同一文件取第二个结构要重做全部打开工作 |
| 读端类型是不可变的拥有型值 | `StructureInfo`、`PaletteItem`、`StateEntry` 大量 `std::string` | 只读浏览也逐项分配字符串 |
| C 扩展接口靠复制结构体前缀 | `sgpk_structure_input` 与 `sgpk_structure_input_ex` | 每加一种内容就再造一个 `_ex`，绑定层难维护 |
| 错误接口分裂 | 打开用 `out_error`，其余用 `sgpk_last_error` / `sgpk_writer_last_error`，还有线程局部全局错误 | FFI 需要理解多套生命周期和错误来源 |
| 写入只能整结构交给库 | `writeSgpk(path, span<StructureInput>)`；C ABI `add` 复制全部输入 | 扫描/转换必须先生成完整 `grid`，再复制一份交给写入器 |
| 默认值替调用方决定代价 | 读默认掩码为 `Blocks \| BlockEntities \| Items` | 只需要方块的投影加载也解析并保留方块实体和物品 |

典型调用方已经为此付费：只用方块/调色板/液体却默认打开全部内容，并生成整 `int32`
网格后遍历；保存时又把满网格复制进 `StructureInput` 和 `vector`；转换读完后还要
重建完整输入结构。

## 3. 现状：性能为什么差

### 3.1 读取路径

`Reader::open` 的实际行为与文档暗示的“按结构解码”不一致：

1. `readWholeFile` 把整个压缩文件读进 `mFile`（`SgpkReader.cpp:22-34,53-64`）。
2. 段表循环对**每个段**做 CRC 和解压，包括所有 pack（`SgpkReader.cpp:131-190`）。
3. 所有解压后的 pack 永久放进 `mPacks`（`SgpkReader.cpp:196`），直到 reader 销毁。
4. C ABI 句柄再复制名称、结构头和所有调色板状态（`sgpk_c.cpp:29-60`）。
5. C ABI 解码先分配临时 `vector<int32_t>`，再 `memcpy` 到调用方数组
   （`sgpk_c.cpp:161-173`）；`sgpk_load` 还要再进入一份 `StructureOwner` 网格。

因此，打开一个只包含很多无关结构的文件，成本是 `O(整个文件 + 全部解压后大小)`，
而不是 `O(段表 + manifest + 被请求的元数据)`。内容掩码只省掉了方块实体和物品段，
并没有省掉无关 pack。

### 3.2 写入路径

1. 一个结构的所有区块候选人同时保存在 `chunkBodies`（`SgpkWriter.cpp:177-219`）。
2. 为了比较“分块 vs 整条”，把全部区块 body 再拼接成一份 `all` 做压缩估算
   （`SgpkWriterParts.cpp:68-78`）。
3. 所有 raw pack、压缩段、文件 body 和最终 `file` 又在内存中依次拼接
   （`SgpkWriter.cpp:340-400`），每份都是与文件同量级的副本。
4. C ABI `sgpk_writer_add` 先把调用方网格 `memcpy` 成自己的结构（`sgpk_write_c.cpp:114-116`）。
5. 最终 pack 用最高压缩档再压一遍；此前为比较已经用低档压过一遍。

对一个 800 万格结构，原始网格约 32 MiB。当前峰值不只是 32 MiB，而是“调用方网格 +
内部网格 + 所有区块候选 + 拼接副本 + raw pack + 压缩段 + 最终文件”的叠加。

## 4. 目标、约束与非目标

目标：

- 常见路径不为未使用的内容付费，不生成调用方不需要的整网格。
- `open` 的成本只与目录和显式请求的元数据有关，与 pack 数量和解压后总大小无关。
- 大结构读取可以按区块消费；写入峰值内存由 pack 大小决定，而不是文件大小。
- 错误明确、所有权明确、FFI 可稳定扩展，类型数量不随内容种类线性增加。
- 同一 `Archive` 可并发读取，库不创建线程，也不依赖服务端/注册表。

约束：

- 不改变 `.sgpk` 1.2 格式；旧文件和旧实现写出的文件必须完全兼容。
- 不删除、不改布局既有 C ABI；新 C 接口只能追加。
- 不引入第三方依赖；仍只依赖标准库与 miniz。
- 旧 C++ 接口继续可用，但新代码只推荐新接口。

非目标：

- 不替换 deflate、不引入 zstd、不改区块记录模式，也不在库内做线程池/异步任务。
- 不做方块映射/Java↔基岩转换，不承诺流式写入与“自动选最小”得到相同体积。

## 5. 设计总则

1. **先借后拷**：读取返回视图，只有 `decode` 才拥有数据；写入只在调用期间借用输入。
2. **按需付费**：默认只加载方块；方块实体、物品、非方块实体逐位显式请求。
3. **小接口面**：一个归档、一个结构视图、一个物化结果；不按内容种类增加句柄和 getter。
4. **失败必须可见**：下标错误、损坏、未请求的内容返回错误或 `nullopt`，不用空值冒充成功。
5. **格式能力优先**：只暴露 manifest/pack 真实支持的能力，不承诺平铺记录能局部解压。
6. **兼容层与新接口分离**：旧接口保持语义，新接口采用更严格、更省的默认值。

## 6. 目标 C++ 接口

新入口为 `include/sgpk/SgpkArchive.h` 与 `include/sgpk/SgpkWriter.h`；现有
`SgpkFormat.h` 保留旧类型和旧函数。`Archive` 是共享句柄，复制成本为常数。

### 6.1 读取

```cpp
enum class Content : std::uint32_t {
    Metadata      = 0,        // 仅结构头、版本方言
    Blocks        = 1u << 0,  // 调色板、网格、液体
    BlockEntities = 1u << 1,  // 原始方块实体 NBT
    Items         = 1u << 2,  // 容器物品
    Entities      = 1u << 3,  // 预留
    All           = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3),
};
enum class Integrity {
    OnAccess,  // 默认：读取某段时才校验 CRC/解压
    Full,      // open 时校验并试解所有段，但不保留 pack
};
struct ArchiveReadOptions {
    Content   content{Content::Blocks};
    Integrity integrity{Integrity::OnAccess};
    std::size_t packCacheBytes{8u << 20};
};
class Archive {
public:
    static Result<Archive> open(std::filesystem::path const&, ArchiveReadOptions = {});
    // 借用内存；调用方保证内存在 Archive 及其派生视图存活期间有效。
    static Result<Archive> openBorrowed(std::span<std::uint8_t const>, ArchiveReadOptions = {});
    // 接管内存，不复制。
    static Result<Archive> openOwned(std::vector<std::uint8_t>, ArchiveReadOptions = {});
    std::size_t structureCount() const noexcept;
    std::optional<StructureView> structure(std::size_t index) const;
    std::optional<StructureView> find(std::string_view name) const;
    Result<void> verify() const; // Full：校验全部段和段内长度，不保留数据
};
```

`struct` 访问失败返回 `nullopt`，`open`/`verify` 失败返回带上下文的 `Error`。
重复结构名是合法文件，`find` 返回第一个匹配项；需要全部结果时调用方遍历 `structureCount`。

```cpp
class StructureView {
public:
    StructureInfoView info() const noexcept; // 字段为 string_view；info 本体不复制
    Edition edition() const noexcept;
    std::uint32_t editionVersion() const noexcept;
    std::string_view sourcePack() const noexcept;
    // 未请求该位时为 nullopt；已请求但文件无该段时返回空 span。
    std::optional<BlockContent> blocks() const noexcept;
    std::optional<std::span<BlockEntityView const>> blockEntities() const noexcept;
    std::optional<std::span<ContainerView const>> containers() const noexcept;
};
```

`PaletteView`、`StateView`、`BlockEntityView`、`ItemView`、`ContainerView` 全部是
`string_view` / `span` 的组合，不逐项分配字符串。调色板、液体、方块实体和物品的
偏移索引在 `open` 时按位建立；原始段字节只保留一份。

```cpp
struct BlockContent {
    std::span<PaletteView const> palette() const noexcept;
    std::span<LiquidEntry const> liquids() const noexcept;

    // 明确需要满网格时才调用；返回结果拥有 grid，并保留 Archive 以维持元数据视图。
    Result<DecodedGrid> decode() const;
    // 放置、转换、校验的首选路径：逐区块回调，不分配整网格。
    // cells 按 (y*dz + z)*dx + x 排列；回调返回 false 表示提前停止。
    template <class Visitor>
    Result<void> visitChunks(Visitor&& visitor) const;
};
struct ChunkView {
    std::int32_t origin[3]; // 相对结构最小角
    std::uint8_t size[3];   // 裁剪后的 dx/dy/dz
    std::span<const std::uint32_t> cells;
};
```

`visitChunks` 的回调只在调用期间看到 `ChunkView`；实现只解压当前 pack，用 16³
固定大小临时缓冲解码，不把整结构放进内存。平铺（mode 5）结构必须整体解压后才能
切片，这是格式限制，文档和 API 都不掩盖这一点。

典型用法因此变成
`Archive::open(path, {.content = Content::Blocks})` → `archive.structure(0)` →
`view->blocks()->visitChunks(...)`；只有导出/校验才调用 `decode()`。错误通过
`Result` 或 `nullopt` 逐层返回，不再用空结构冒充成功。

### 6.2 写入

写入器不再要求调用方先构造拥有型 `StructureInput`。输入是视图，库只在调用期间借用；
调色板等小元数据会在调用内复制，网格和附加内容立即编码到临时文件。

```cpp
struct StructureDescView {
    std::string_view name;
    std::int32_t min[3];
    std::int32_t size[3];
    std::span<PaletteView const> palette;
    Edition edition{Edition::Unknown};
    std::uint32_t editionVersion{};
    std::string_view sourcePack;
};
struct StructureInputView {
    StructureDescView desc;
    std::span<const std::int32_t> grid;
    std::span<const LiquidEntry> liquids;
    std::span<const BlockEntityView> blockEntities;
    std::span<const ContainerView> containers;
};
enum class Encoding {
    Stream,   // 只写区块记录；恒定内存，适合扫描/转换边生成边写
    Smallest, // 比较分块与整条，文件尽量小；需要完整网格
    Flat,     // 强制结构级整条记录
};
class ArchiveWriter {
public:
    static Result<ArchiveWriter> create(std::filesystem::path const&, ArchiveWriteOptions = {});
    Result<void> writeStructure(StructureInputView const&, Encoding = Encoding::Smallest);
    Result<StructureSink> beginChunkedStructure(StructureDescView const&);
    Result<void> finish(); // 原子替换目标文件；失败不破坏旧文件
};
class StructureSink {
public:
    Result<void> writeChunk(BlockChunkView const&);
    Result<void> writeLiquids(std::span<const LiquidEntry>);
    Result<void> writeBlockEntities(std::span<const BlockEntityView>);
    Result<void> writeContainers(std::span<const ContainerView>);
    Result<void> commit();
};
```

`StructureSink` 不接受 `Smallest`：边生成边写时无法在不保留整结构的前提下与整条编码
比较。需要自动选小就使用完整网格的 `writeStructure`；需要低内存就明确用 `Stream`。
这是一条显式取舍，不再由库暗中缓存全部候选。
`ArchiveWriteOptions`：
```cpp
enum class Compression { Fast, Balanced, Size };
struct ArchiveWriteOptions {
    Compression compression{Compression::Balanced}; // 1 / 6 / 9 档
    std::size_t packTarget{1u << 20};
    Content     content{Content::All};              // 写默认不丢数据
};
```
旧 `writeSgpk` 继续使用最高压缩档和原选择策略；新接口默认 `Balanced`，需要极致体积时
显式选 `Size`。相同压缩档和编码选择下，新写端应产出与旧写端逐字节相同的文件。

### 6.3 错误与所有权

```cpp
struct Error {
    ErrorCode code;
    std::string message;
    std::uint64_t fileOffset{};
    std::size_t structure{};
    SectionType section{};
};
template <class T>
class Result {
public:
    bool ok() const noexcept; T& value() &; T const& value() const&;
    Error const& error() const noexcept;
};
```
- `ErrorCode` 至少区分参数非法、找不到、内容未请求、I/O、损坏、版本不支持、内存不足；
  `Result<T>` 是 C++20 下的最小结果类型，不引入异常或第三方库。
- `Archive`、`StructureView`、`DecodedGrid` 共享同一不可变状态，视图不会因调用方
  移动某个结果而悬空；内存由引用计数管理。
- `DecodedGrid` 拥有网格；其他读取内容为视图，生命周期由其保留的归档状态保证。
- 写入输入只在单次调用期间被借用，成功后调用方可立即释放。

## 7. C ABI v2

旧 `include/sgpk.h` 是稳定 ABI，必须继续可编译、可链接；新接口用同头文件中的
`sgpk_archive_*` 段追加，不修改任何旧结构体。

设计规则：

1. 请求使用带 `struct_size` 和 `abi_version` 的结构体并只追加字段，不再新建 `_ex2`。
2. 所有操作返回 `sgpk_status`，错误写入调用方提供的 `sgpk_error`，不依赖线程局部
   `last_error`。
3. 读取返回计数 + 连续 span；解码写入调用方缓冲区并传字节数；区块消费用回调。
4. 写入输入为 const 视图，成功返回后不再引用；禁止在 ABI 内部先复制整网格。

示意（不是最终头文件）：

```c
typedef struct sgpk_error { int32_t code; char message[256];
    uint64_t file_offset; size_t structure; } sgpk_error;
typedef struct sgpk_archive_open_desc { uint32_t struct_size, abi_version;
    const char* path; const uint8_t* memory; size_t memory_size; /* path/memory 二选一 */
    uint32_t content, integrity; uint64_t pack_cache_bytes; } sgpk_archive_open_desc;
sgpk_status sgpk_archive_open(const sgpk_archive_open_desc*, sgpk_archive**, sgpk_error*);
sgpk_status sgpk_archive_palette(sgpk_archive*, size_t structure, sgpk_palette_span*, sgpk_error*);
sgpk_status sgpk_archive_visit_chunks(sgpk_archive*, size_t structure,
                                      sgpk_chunk_fn, void* user, sgpk_error*);
```

## 8. 内部实现结构

### 8.1 读端

拆成四个只读组件，公共类只做门面：

1. **SectionSource**：按偏移/长度读取，文件用互斥保护的 `ReadAt`，内存输入直接切片。
2. **SectionCodec**：一次一段：读 stored → 校验 CRC → 按 rawSize 限额解压，不复制结果。
3. **ManifestIndex**：解析 header、段表、manifest，保留结构头和 `(packId, offset)` 索引。
4. **PackCache**：按 packId 缓存解压后的 pack，LRU 上限 `packCacheBytes`；超大 pack 单次借用。

`open` 顺序：

- 读取并校验 header、段表、manifest；不触碰 pack。
- 按 `Content` 只解压并索引调色板/液体/方块实体/物品；Edition 段作为小元数据读取。
- `Integrity::Full` 额外校验所有段的 CRC 并能成功解压；解压结果不保留。
- 未请求的位记为“未加载”，其原始段既不读取也不解压。

`decode` / `visitChunks` 才读取 pack。每解压一个 pack，先通过 manifest 的引用定位
区块记录，再用固定 16³ 缓冲解码；`decode` 直接散写到输出网格，`visitChunks`
直接回调。全网格路径不再生成中间 `vector<int32_t>` 再复制。

调色板、方块实体、物品段解析为“原始字节块 + 偏移/长度数组 + 视图”，不再为每个名称、
状态值、NBT 或物品数据单独分配 `std::string` / `vector<uint8_t>`。

### 8.2 写端

1. 校验尺寸、体积、索引和掩码后，创建同目录临时文件。
2. 每个结构按 16³ 区块读取/接收数据，立即编码记录并追加到当前 pack 缓冲；
   pack 达到 `packTarget` 就压缩写入临时文件，记录该 pack 的段位置。
3. 调色板、液体、方块实体、物品、Edition 各自追加到自己的段缓冲/临时段，不保留
   调用方指针，也不保留所有结构完整的附加数据。
4. `Smallest` 的候选比较用“压缩计数流”而不是拼接整份候选后再保存两份；胜出方案
   才编码进 pack。`Stream` 完全没有这一步。
5. 最终 pack 只在封包时按目标压缩档压一次。
6. `finish` 写 manifest，回填段表与 header CRC；关闭并原子替换目标文件。
   中途失败删除临时文件，旧目标保持不动。

峰值内存目标为 `packTarget + 调色板/索引 + 一个区块及压缩窗口`，与文件总大小无关。
需要多结构时逐结构写，结构之间不保留网格。

### 8.3 内存边界

`open`/`visitChunks` 的峰值是“已请求元数据 + pack 缓存上限 + 当前 pack + 16³ 缓冲”，
`decode` 另加 `volume * 4` 输出网格，`Stream` 写入只保留 pack 缓冲、一个区块和压缩窗口。
`Smallest` 另加计数流缓冲，不再有整文件或所有候选副本。

## 9. 兼容与迁移

旧接口不是直接删除，而是逐步变成适配层：

| 旧接口 | 新接口 | 迁移说明 |
|---|---|---|
| `Reader::open` | `Archive::open` | 旧版保留整文件行为；新版默认 `Blocks`、按需校验 |
| `Reader::structure` | `Archive::structure` + `StructureView::info` | 不再按值复制 `StructureInfo` |
| `paletteItem`/`*Count`/`*At` 循环 | `palette()` / `liquids()` / `blockEntities()` span | 一次拿完整范围 |
| `Reader::decode` | `BlockContent::decode` / `visitChunks` | 放置路径改用区块回调 |
| `sgpk_load` | `sgpk_archive_open` + `sgpk_archive_decode_grid` | 旧函数保留，内部转调新读端 |
| `writeSgpk` | `ArchiveWriter::writeStructure` / `StructureSink` | 旧函数保留为 `Size` + `Smallest` 适配 |
| `sgpk_writer_add(_ex)` | v2 写入描述 + 区块/内容写入函数 | 不再复制整网格 |
| `sgpk_last_error` | `sgpk_error` 出参 | 旧函数继续维护旧错误语义 |

具体迁移目标：只需方块时用 `Content::Blocks` + `visitChunks`；直接写转换结果时用
`StructureSink`；保存端直接以借用视图构造输入，删除网格复制。

## 10. 实施顺序与验收

### 10.1 分阶段

1. 先补基准和损坏夹具，不改公共 API。
2. 拆出 SectionSource/ManifestIndex/PackCache，旧 `Reader` 转调新内部实现，保持旧语义。
3. 新增 C++ 读接口，并迁移需要按区块消费的调用方。
4. 新增 C++ 写接口；验证旧写端与新写端在相同档位下字节一致。
5. 新增 C ABI v2，旧 C 符号只做适配；预编译库与文档同步。
6. 最后才删除内部整文件/全量候选路径；旧 ABI 不删除。

### 10.2 基准方法

固定种子生成仓库外夹具：小结构、800 万格地形、高熵噪声、稀疏结构、多结构共享
pack、含无关结构的 pack、平铺记录、损坏段。记录至少 10 次中位耗时（冷/热文件分开）、
峰值内存、实际读取字节数、文件字节数/结构数/pack 数，以及新旧写端同档输出的 SHA-256。

### 10.3 验收门槛

- 旧回归全部通过；旧 C ABI 符号、结构体布局和默认语义不变。
- 默认 `OnAccess` 下 `Archive::open` 不读取、不解压任何 pack；只读一个无关结构时，
  读取字节数不随其它结构占用的 pack 增大。
- `visitChunks` 处理 800 万格结构时额外内存不超过 `packCacheBytes + 1 MiB`，
  且不出现 `volume * 4` 的分配。
- `Stream` 写入 800 万格结构时峰值额外内存不随文件大小线性增长，目标为
  `2 * packTarget + 1 MiB` 以内。
- 同压缩档 `Smallest` 输出与旧写端逐字节一致；不同档位允许体积变化，但必须显式选择。
- 新接口 `open` 相对旧 `open` 在“pack 占文件主体”的用例上读取字节数和耗时均显著下降
  （以本机旧版本为基线，目标至少 10 倍），不以绝对毫秒作为固定门槛。
- 损坏 CRC、截断、越界引用在访问对应段时返回 `Corrupt`；`Integrity::Full` 在打开时返回。

### 10.4 风险与对应措施

- **延迟发现损坏**：默认 `OnAccess` 改变报错时机；提供 `Full`，并在文档明确两者。
- **共享缓存的锁竞争**：先保证正确，基准暴露锁热点后再改为每线程本地缓存；公共
  `Archive` 保持不可变。
- **平铺记录无法流式**：`visitChunks` 对 mode 5 明确标记需要整结构解码；`Stream`
  写端永不生成 mode 5。
- **新默认压缩档/ABI 扩展**：新旧 API 分开，兼容入口继续用 `Size`；ABI 描述结构只追加
  字段，并为旧版本初始化补测试。
