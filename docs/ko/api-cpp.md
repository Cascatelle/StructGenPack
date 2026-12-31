# C++ API

공개 헤더: `include/sgpk/SgpkArchive.h`, `include/sgpk/SgpkWriter.h`(권장) 및 `include/sgpk/SgpkFormat.h`(호환 인터페이스), 네임스페이스는 모두 `sgpk`입니다. 표준 라이브러리와 miniz만 필요하며 Minecraft 서버 구현에 의존하지 않습니다.

## 권장 인터페이스 (1.5.0)

### 읽기

```cpp
ArchiveReadOptions options;
options.content = Content::Blocks; // 기본적으로 팔레트, 그리드, 액체만 로드
options.integrity = Integrity::OnAccess;
auto opened = Archive::open(path, options);
if (!opened.ok()) { /* opened.error().message */ }
auto archive = std::move(opened).value();

auto view = archive.structure(0); // std::optional<StructureView>
auto blocks = view ? view->blocks() : std::nullopt;
if (blocks) {
    auto error = blocks->visitChunks([](ChunkView const& chunk) {
        // chunk.origin은 구조 최소 모서리 기준, cells는 (y*dz+z)*dx+x 순서
        return true;
    });
    // 전체 그리드가 필요할 때만 호출:
    auto grid = blocks->decode(); // Result<DecodedGrid>
    auto own = std::move(grid).value().takeCells();
}
```

- `Content`는 Blocks / BlockEntities / Items / Entities를 독립적으로 제어; 요청하지 않은 비트는 `nullopt`.
- `Archive::open`은 header, 섹션 테이블, manifest와 명시적으로 요청한 메타데이터만 읽고 pack을 건드리지 않음.
- `Integrity::OnAccess`는 섹션 접근/디코딩 시 CRC를 검증; `Integrity::Full`은 열 때 모든 섹션을 검증.
- `packCacheBytes`는 압축 해제된 pack의 LRU 캐시 상한을 제어하며 기본 8 MiB.
- `openBorrowed(span)`은 메모리를 빌리고, `openOwned(vector)`는 메모리를 넘겨받음; 둘 다 파일을 복사하지 않음.
- `StructureInfoView`, `PaletteView`, `ItemView` 등은 `string_view` / `span`을 사용; `DecodedGrid`는 그리드를 소유하고 `takeCells()`로 복사 없이 변환기로 넘길 수 있음.
- 오류는 `Result<T>`와 `Error{code, message, fileOffset, structure, section}`을 사용; 구조 인덱스 오류는 `std::optional`로 반환하고, 요청하지 않은 내용은 `nullopt`로 구분.

### 쓰기

```cpp
StructureDescView desc; // name/min/size/palette/edition/sourcePack
StructureInputView input{desc, grid, liquids, blockEntities, containers};
ArchiveWriteOptions options;
options.compression = Compression::Balanced;
auto writer = ArchiveWriter::create(path, options);
auto written = writer.value().writeStructure(input, Encoding::Stream);
auto finished = writer.value().finish(); // 원자적 교체, 실패해도 기존 파일 파괴 안 함
```

- 입력은 모두 빌려 쓰는 뷰이므로 호출 반환 후 해제 가능; writer는 전체 그리드를 복사하지 않음.
- `Encoding::Stream`은 청크 단위로 쓰며 메모리가 파일 크기와 무관; `Encoding::Smallest`는 청크와 전체 인코딩을 비교(전체 그리드 필요); `Encoding::Flat`은 전체 레코드를 강제.
- `Compression::Fast/Balanced/Size`는 miniz의 1/6/9 단계에 해당; 이전 `writeSgpk`는 `Size`를 고정 사용.
- `beginChunkedStructure(desc)`는 `StructureSink`를 반환하며 16³ 청크 단위로 쓰고 커밋 가능; 자동 최소 선택은 받지 않아 백그라운드에 전체 구조를 유지하지 않음.
- 쓰기는 먼저 같은 디렉터리의 임시 파일에 기록되고 `finish`가 성공한 뒤에만 목표를 교체. `ArchiveWriter`가 커밋되지 않으면 명확한 오류가 남으며 반쪽 파일을 조용히 생성하지 않음.

## 호환 인터페이스 (1.4.0 및 이전)

다음 인터페이스는 계속 유지되며 새 읽기·쓰기 구현으로 위임되므로 구 호출자가 마이그레이션하는 동안 사용하기 적합합니다.

### 데이터 구조

```cpp
struct StateEntry { std::string key; std::string value; std::uint8_t type{8}; };
struct PaletteItem { std::string name; std::vector<StateEntry> states; };

struct LiquidEntry { std::uint32_t cell{}; std::uint32_t paletteId{}; };

struct BlockEntityInput {
    std::uint64_t cell{};
    std::vector<std::uint8_t> nbt;  // 원시 NBT 바이트, 내용은 호출자가 결정
};

struct StructureInput {
    std::string name;
    std::int32_t min[3]{};
    std::int32_t size[3]{};
    std::vector<PaletteItem> palette;      // 0번은 기본 블록이어야 함
    std::vector<std::int32_t> grid;        // -1 = 기본값; x·sizeY·sizeZ + y·sizeZ + z
    std::vector<LiquidEntry> liquids;
    std::vector<BlockEntityInput> blockEntities;
};
```

`StructureInfo`는 읽기 쪽이 반환하는 구조 헤더입니다(`name`, `min`, `size`, `cells`, `chunks`).

1.2 확장 (선택 필드):

```cpp
enum class Edition : std::uint8_t { Unknown = 0, Java = 1, Bedrock = 2 };

struct ItemData {
    std::uint32_t slot{}; std::string id; std::uint16_t count{};
    std::uint16_t damage{0xFFFF}; std::vector<std::uint8_t> data;
};
struct Container { std::uint64_t cell{}; std::vector<ItemData> items; };
```

`StructureInput` 추가 필드: `Edition edition`, `std::uint32_t editionVersion`, `std::string sourcePack`, `std::vector<Container> containers` (채우지 않으면 1.1과 동등한 파일 출력).

## 콘텐츠 마스크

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

블록은 항상 읽고, 블록 엔티티/아이템은 마스크에 따라 로드하거나 저장합니다. 이전 `open(path)`는 기본 마스크와 동등합니다.

## 쓰기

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

한 번에 여러 구조를 씁니다. 쓰기 쪽은 팩 분할, 청크 인코딩, 전체/청크 선택, 팩 내 중복 제거를 담당합니다. `packTarget`은 비압축 누적 바이트의 팩 분할 임계값(기본 1 MiB)이고, `mask`로 끈 섹션은 기록되지 않습니다.

예제는 [C ABI 레퍼런스](api-c.md)의 "쓰기" 구조체 대응 관계를 참고하세요. C++ 쪽에서는 `StructureInput`을 직접 채우면 됩니다.

## 읽기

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

`open`은 새 아카이브 계층을 통해 모든 섹션을 검증하고, `decode`는 구조별로 pack을 읽습니다. `Reader`는 호환 어댑터일 뿐이며 새 코드는 `Archive`를 사용해야 합니다.

`BlockEntityView`의 `nbt`는 `std::span<std::uint8_t const>`이며 reader 내부 데이터를 가리킵니다.

## 인코딩 규약

읽기/쓰기 쪽은 `include/sgpk/SgpkChunk.h`의 레코드 인코딩(mode 0–7)과 `SgpkDetail.h`의 varint/deflate/CRC32 기본 연산을 공유합니다. 형식 세부 사항은 [형식 규격](format.md)을 참고하세요.

## 버전과 제한

- 형식 major = 1, minor = 2; `kVersionMajor` / `kVersionMinor`는 `SgpkFormat.h`에 있습니다.
- 단일 구조 팔레트 ≤ 65535항목; 청크 레코드 크기 1..16; 비트 패킹 너비 1..16.
- 단일 구조 셀 수는 64비트 카운트 한도에만 제약됩니다.
