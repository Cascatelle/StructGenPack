# C++ API

公開ヘッダー：`include/sgpk/SgpkArchive.h`、`include/sgpk/SgpkWriter.h`（推奨）と
`include/sgpk/SgpkFormat.h`（互換インターフェース）、名前空間はすべて `sgpk` です。
標準ライブラリと miniz のみが必要で、Minecraft サーバーに依存しません。

## 推奨インターフェース（1.5.0）

### 読み取り

```cpp
ArchiveReadOptions options;
options.content = Content::Blocks; // 既定ではパレット、グリッド、液体のみ読み込む
options.integrity = Integrity::OnAccess;
auto opened = Archive::open(path, options);
if (!opened.ok()) { /* opened.error().message */ }
auto archive = std::move(opened).value();

auto view = archive.structure(0); // std::optional<StructureView>
auto blocks = view ? view->blocks() : std::nullopt;
if (blocks) {
    auto error = blocks->visitChunks([](ChunkView const& chunk) {
        // chunk.origin は構造物の最小角からの相対座標、cells は (y*dz+z)*dx+x の順
        return true;
    });
    // グリッド全体が必要なときだけ呼ぶ：
    auto grid = blocks->decode(); // Result<DecodedGrid>
    auto own = std::move(grid).value().takeCells();
}
```

- `Content` は Blocks / BlockEntities / Items / Entities を独立に制御します；要求されなかったビットは `nullopt` です。
- `Archive::open` は header、セクションテーブル、manifest、明示的に要求されたメタデータのみを読み、pack には触れません。
- `Integrity::OnAccess` はセクションへのアクセス/デコード時に CRC を検証します；`Integrity::Full` はオープン時にすべてのセクションを検証します。
- `packCacheBytes` は展開した pack の LRU キャッシュ上限を制御し、既定は 8 MiB です。
- `openBorrowed(span)` はメモリを借用し、`openOwned(vector)` はメモリを引き取ります；どちらもファイルをコピーしません。
- `StructureInfoView`、`PaletteView`、`ItemView` などは `string_view` / `span` を使います；
  `DecodedGrid` はグリッドを所有し、`takeCells()` でコピーなしに変換器へ移譲できます。
- エラーは `Result<T>` と `Error{code, message, fileOffset, structure, section}` を使います；
  構造物添字のエラーは `std::optional` で返し、要求されていない内容は `nullopt` で区別します。

### 書き込み

```cpp
StructureDescView desc; // name/min/size/palette/edition/sourcePack
StructureInputView input{desc, grid, liquids, blockEntities, containers};
ArchiveWriteOptions options;
options.compression = Compression::Balanced;
auto writer = ArchiveWriter::create(path, options);
auto written = writer.value().writeStructure(input, Encoding::Stream);
auto finished = writer.value().finish(); // アトミック置換、失敗しても旧ファイルを壊さない
```

- 入力はすべて借用ビューで、呼び出しが戻った後に解放できます；writer はグリッド全体をコピーしません。
- `Encoding::Stream` はチャンクごとに書き込み、メモリ使用量がファイルサイズに依存しません；`Encoding::Smallest` はチャンク化と
  全体エンコードを比較します（グリッド全体が必要）；`Encoding::Flat` は全体レコードを強制します。
- `Compression::Fast/Balanced/Size` は miniz の 1/6/9 レベルに対応します；旧 `writeSgpk` は常に `Size` を使います。
- `beginChunkedStructure(desc)` は `StructureSink` を返し、16³ チャンクごとに書き込んでコミットできます；
  自動選択による最小化は行わず、バックグラウンドで構造物全体を保持することを避けます。
- 書き込みはまず同じディレクトリの一時ファイルに出力されます；`finish` が成功してからターゲットを置き換えます。`ArchiveWriter` が未コミットの場合は
  明確なエラーが残り、黙って半端なファイルを生成することはありません。

## 互換インターフェース（1.4.0 以前）

以下のインターフェースは引き続き残され、新しい読み書き実装へ転送されます。旧呼び出し側の移行期間中の使用に適しています。

### データ構造

```cpp
struct StateEntry { std::string key; std::string value; std::uint8_t type{8}; };
struct PaletteItem { std::string name; std::vector<StateEntry> states; };

struct LiquidEntry { std::uint32_t cell{}; std::uint32_t paletteId{}; };

struct BlockEntityInput {
    std::uint64_t cell{};
    std::vector<std::uint8_t> nbt;  // 生の NBT バイト列、内容は呼び出し側が決める
};

struct StructureInput {
    std::string name;
    std::int32_t min[3]{};
    std::int32_t size[3]{};
    std::vector<PaletteItem> palette;      // 0 番は既定ブロックであるべき
    std::vector<std::int32_t> grid;        // -1 = 既定；x·sizeY·sizeZ + y·sizeZ + z
    std::vector<LiquidEntry> liquids;
    std::vector<BlockEntityInput> blockEntities;
};
```

`StructureInfo` は読み取り側が返す構造物ヘッダーです（`name`、`min`、`size`、`cells`、`chunks`）。

1.2 拡張（オプションのフィールド）：

```cpp
enum class Edition : std::uint8_t { Unknown = 0, Java = 1, Bedrock = 2 };

struct ItemData {
    std::uint32_t slot{}; std::string id; std::uint16_t count{};
    std::uint16_t damage{0xFFFF}; std::vector<std::uint8_t> data;
};
struct Container { std::uint64_t cell{}; std::vector<ItemData> items; };
```

`StructureInput` に追加：`Edition edition`、`std::uint32_t editionVersion`、
`std::string sourcePack`、`std::vector<Container> containers`（埋めなければ 1.1 と同等のファイルを出力）。

## コンテンツマスク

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

ブロックは常に読み込まれます；ブロックエンティティ/物品はマスクに従って読み込み/保存されます。旧 `open(path)` は既定マスクと同等です。

## 書き込み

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

複数の構造物を一度に書き込みます；書き込み側がパック分割、チャンクエンコード、全体/チャンク化の選択、パック内の重複除去を担います。
`packTarget` は非圧縮の累計バイト数によるパック分割しきい値で、既定は 1 MiB です；`mask` で無効にされたセクションは書き込まれません。

例は [C ABI リファレンス](api-c.md) の「書き込み」の構造体対応関係を参照してください。C++ 側では `StructureInput` を直接埋めるだけです。

## 読み取り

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

`open` は新しいアーカイブ層を通じてすべてのセクションを検証し、`decode` は構造物ごとに pack を読みます；`Reader` は互換アダプターにすぎず、
新しいコードは `Archive` を使うべきです。

`BlockEntityView` の `nbt` は `std::span<std::uint8_t const>` で、reader 内部のデータを指します。

## エンコード規約

読み取り側/書き込み側は `include/sgpk/SgpkChunk.h` のレコードエンコード（モード 0–7）と `SgpkDetail.h`
の varint/deflate/CRC32 プリミティブを共有します；形式の詳細は [フォーマット仕様](format.md) を参照してください。

## バージョンと制限

- フォーマット major = 1、minor = 2；`kVersionMajor` / `kVersionMinor` は `SgpkFormat.h` にあります。
- 単一構造物のパレット ≤ 65535 項目；チャンクレコードサイズ 1..16；ビットパッキング幅 1..16。
- 単一構造物のセル数は 64 ビットカウントによってのみ制限されます。
