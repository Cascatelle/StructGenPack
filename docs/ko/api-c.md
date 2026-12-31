# C ABI 레퍼런스

헤더 파일: [`include/sgpk.h`](../../include/sgpk.h). 모든 함수는 C 링크로 내보내지며, `0`을 반환하면 성공입니다.

## 약속

- 구조체/문자열 포인터 수명: `sgpk_reader`가 반환한 포인터는 해당 reader 소유이며 닫으면 무효화됩니다. `sgpk_structure_data` 내부의 포인터는 해당 구조 소유이며 `sgpk_free_structure`를 호출하면 무효화됩니다.
- 오류 정보: 열기 계열 함수는 `const char** out_error`로 반환하고, 나머지 함수는 `sgpk_last_error(reader)`(writer는 `sgpk_writer_last_error(writer)`)를 사용합니다.
- 스레드: 같은 reader/writer를 여러 스레드에서 동시에 호출하지 마세요. 다른 핸들은 서로 영향을 주지 않습니다.
- 쓰기 쪽 `sgpk_writer_add`는 모든 입력(문자열, 그리드, 부가 레이어, 블록 엔티티 바이트)을 복사하므로 반환 후 호출자는 자신의 데이터를 즉시 해제할 수 있습니다.

## 읽기: 단계별 임의 접근

```c
typedef struct sgpk_structure_info {
    const char* name;    /* UTF-8, reader 소유 */
    int32_t     min[3];
    int32_t     size[3];
    uint64_t    cells;   /* 비기본 셀 수 */
    uint32_t    chunks;
} sgpk_structure_info;

typedef struct sgpk_state {
    const char* key;
    const char* value;
    uint8_t     type;    /* 1=Byte 3=Int 8=String */
} sgpk_state;

typedef struct sgpk_palette_item {
    const char*       name;
    uint32_t          state_count;
    const sgpk_state* states;
} sgpk_palette_item;
```

| 함수 | 설명 |
|---|---|
| `sgpk_open(path, &error)` | 파일 열기, 성공 시 핸들 반환 |
| `sgpk_close(reader)` | 닫고 해제 |
| `sgpk_last_error(reader)` | 최근 실패 이유; `NULL`이면 전역 최근 오류 |
| `sgpk_structure_count(reader)` | 구조 수 |
| `sgpk_structure_at(reader, index, &info)` | 구조 헤더 가져오기 |
| `sgpk_palette_count(reader, index)` | 팔레트 항목 수 |
| `sgpk_palette_at(reader, index, paletteIndex, &item)` | 팔레트 항목 가져오기 |
| `sgpk_decode_grid(reader, index, out)` | 호출자의 `int32_t` 배열로 전체 그리드 디코딩(길이는 `size` 부피, `-1` = 기본값) |

부가 레이어와 블록 엔티티:

| 함수 | 설명 |
|---|---|
| `sgpk_liquid_count(reader, index)` / `sgpk_liquid_at(...)` | 부가 레이어 항목(`cell`, `palette_id`) |
| `sgpk_block_entity_count(reader, index)` / `sgpk_block_entity_at(...)` | 블록 엔티티(`cell`, NBT 바이트, 길이) |

전체 읽기 예제:

```c
sgpk_reader* reader = sgpk_open("sample.sgpk", &error);
for (size_t i = 0; i < sgpk_structure_count(reader); ++i) {
    sgpk_structure_info info;
    sgpk_structure_at(reader, i, &info);

    size_t volume = (size_t)info.size[0] * info.size[1] * info.size[2];
    int32_t* grid = (int32_t*)malloc(volume * sizeof(int32_t));
    sgpk_decode_grid(reader, i, grid);
    /* grid[x*sizeY*sizeZ + y*sizeZ + z], -1 = 기본 블록 */

    sgpk_palette_item item;
    sgpk_palette_at(reader, i, 0, &item);
    free(grid);
}
sgpk_close(reader);
```

## 읽기: 구조 전체를 한 번에 가져오기

```c
typedef struct sgpk_structure_data {
    sgpk_structure_info  info;
    uint32_t             palette_count;
    sgpk_palette_item*   palette;
    int32_t*             grid;      /* -1 = 기본값 */
    uint32_t             liquid_count;
    sgpk_liquid*         liquids;
    uint32_t             block_entity_count;
    sgpk_block_entity*   block_entities;
    void*                internal;  /* 접근하지 마세요 */
} sgpk_structure_data;

int  sgpk_load(const char* path, size_t structure_index,
               sgpk_structure_data* out, const char** out_error);
void sgpk_free_structure(sgpk_structure_data* data);
```

`sgpk_load`는 파일을 열고 지정 구조를 디코딩해 모든 내용을 반환합니다. 성공하면 `out`은 호출자가 `sgpk_free_structure`로 해제합니다. 실패 시 0이 아닌 값을 반환하며 `*out_error`가 원인을 가리킵니다.

## 쓰기: `.sgpk` 직접 생성

```c
typedef struct sgpk_structure_input {
    const char*       name;          /* NULL 가능 */
    int32_t           min[3];
    int32_t           size[3];
    uint32_t          palette_count;
    const sgpk_palette_item* palette; /* 0번은 기본 블록이어야 함 */
    const int32_t*    grid;           /* size 부피; NULL이면 전부 기본값 */
    uint32_t          liquid_count;
    const sgpk_liquid* liquids;
    uint32_t          block_entity_count;
    const sgpk_block_entity* block_entities;
} sgpk_structure_input;
```

| 함수 | 설명 |
|---|---|
| `sgpk_writer_create(path, &error)` | 쓰기 객체 생성(이 시점에는 디스크에 쓰지 않음) |
| `sgpk_writer_add(writer, &input, &error)` | 구조 추가, 여러 번 호출 가능 |
| `sgpk_writer_finish(writer, &error)` | 인코딩 후 파일 쓰기; 성공은 한 번만 가능 |
| `sgpk_writer_bytes(writer)` | 쓰기 완료 후 파일 바이트 수 |
| `sgpk_writer_last_error(writer)` | 최근 오류 |
| `sgpk_writer_destroy(writer)` | 해제 |

예제:

```c
sgpk_writer* writer = sgpk_writer_create("out.sgpk", &error);
sgpk_writer_add(writer, &input, &error);
sgpk_writer_finish(writer, &error);
printf("wrote %llu bytes\n", (unsigned long long)sgpk_writer_bytes(writer));
sgpk_writer_destroy(writer);
```

## 콘텐츠 마스크 (로드/저장 선택)

```c
#define SGPK_CONTENT_BLOCKS          (1u << 0)
#define SGPK_CONTENT_BLOCK_ENTITIES  (1u << 1)
#define SGPK_CONTENT_ITEMS           (1u << 2)
#define SGPK_CONTENT_ENTITIES        (1u << 3)
#define SGPK_CONTENT_DEFAULT         (BLOCKS | BLOCK_ENTITIES | ITEMS)
#define SGPK_CONTENT_ALL             (DEFAULT | ENTITIES)

sgpk_reader* sgpk_open_ex(const char* path, uint32_t content_mask, const char** out_error);
uint32_t     sgpk_content_mask(const sgpk_reader* reader);

void sgpk_writer_set_content_mask(sgpk_writer* writer, uint32_t content_mask);
```

- 이전 `sgpk_open`은 `sgpk_open_ex(path, SGPK_CONTENT_DEFAULT, ...)`와 동등;
- 요청하지 않은 블록 엔티티/아이템 섹션은 파싱하지 않고 메모리에 상주하지 않으며, 해당 getter는 0을 반환;
- 블록은 항상 로드(마스크가 0이어도 palette/grid를 읽을 수 있음);
- 쓰기 마스크에서 끈 내용은 구조체에 채워도 기록하지 않으며, 출력은 1.1의 간소화된 파일과 동등할 수 있음.

## 1.2: 버전 에디션과 컨테이너 아이템

읽기:

```c
typedef enum sgpk_edition {
    SGPK_EDITION_UNKNOWN = 0, SGPK_EDITION_JAVA = 1, SGPK_EDITION_BEDROCK = 2,
} sgpk_edition;

typedef struct sgpk_item {
    uint32_t slot; const char* id; uint16_t count; uint16_t damage;
    const uint8_t* data; uint32_t data_size;
} sgpk_item;

uint8_t     sgpk_structure_edition(reader, index);
uint32_t    sgpk_structure_edition_version(reader, index);
const char* sgpk_structure_source_pack(reader, index);

size_t sgpk_container_count(reader, index);
int    sgpk_container_at(reader, index, container, uint64_t* cell, uint32_t* item_count);
int    sgpk_container_item_at(reader, index, container, item, sgpk_item* out);
```

`sgpk_item`의 `id` / `data`는 reader 소유입니다. 이전 파일에 해당 섹션이 없으면 edition은 0, container_count는 0을 반환합니다.

쓰기 (이전 구조체는 변경하지 않고 확장 구조체를 추가):

```c
typedef struct sgpk_container_input {
    uint64_t cell; uint32_t item_count; const sgpk_item* items;
} sgpk_container_input;

typedef struct sgpk_structure_input_ex {
    /* sgpk_structure_input과 동일한 앞 10개 필드 */
    ...
    uint8_t edition; uint32_t edition_version; const char* source_pack;
    uint32_t container_count; const sgpk_container_input* containers;
} sgpk_structure_input_ex;

int sgpk_writer_add_ex(sgpk_writer*, const sgpk_structure_input_ex*, const char** out_error);
```

`sgpk_writer_add_ex`는 `sgpk_writer_add`와 사용법이 같습니다. 확장 필드를 채우지 않으면 출력은 1.1과 동등합니다.

## C ABI v2: 아카이브, 온디맨드 뷰, 스트리밍 쓰기 (1.5.0)

이전 함수는 모두 유지됩니다. 새 코드는 `sgpk_archive_*`와 `sgpk_archive_writer_*`를 사용합니다:

```c
typedef struct sgpk_archive_open_desc {
    uint32_t struct_size;   /* sizeof(sgpk_archive_open_desc) */
    uint32_t abi_version;   /* SGPK_ARCHIVE_ABI_VERSION */
    const char* path;       /* memory와 둘 중 하나 */
    const uint8_t* memory;
    size_t memory_size;
    uint32_t content;       /* SGPK_CONTENT_*; 0은 메타데이터만 */
    uint32_t integrity;     /* 0=OnAccess, 1=Full */
    uint64_t pack_cache_bytes;
} sgpk_archive_open_desc;

sgpk_status sgpk_archive_open(const sgpk_archive_open_desc* desc,
                              sgpk_archive** out, sgpk_error* error);
```

- 각 요청 구조는 `struct_size`와 `abi_version == 2`로 검증; 후속 버전은 필드만 추가.
- `sgpk_status`는 0이 성공; 오류는 호출자의 `sgpk_error`(고정 메시지 버퍼)에도 기록되며 더 이상 스레드 로컬 `last_error`에 의존하지 않음.
- `sgpk_archive_open`은 기본적으로 메타데이터만 읽음; `Integrity::OnAccess`는 pack을 읽지 않음. 메모리 열기는 `memory`를 빌려 쓰므로 호출자는 아카이브 수명 동안 유효함을 보장해야 함.
- `sgpk_archive_palette`는 `sgpk_palette_span`(`items + count`)을 반환; `sgpk_archive_liquids` / `block_entities` / `containers`는 연속 뷰 + 개수를 반환. 모든 포인터는 아카이브 소유이며 닫으면 무효.
- `sgpk_archive_decode_grid(archive, index, out, cell_count, error)`는 호출자 버퍼에 쓰며, `cell_count`는 `size.x*size.y*size.z`와 같아야 함.
- `sgpk_archive_visit_chunks`는 콜백으로 16³ 청크 단위로 소비하며, 콜백이 0이 아닌 값을 반환하면 조기 중지 가능.
- `sgpk_archive_verify`는 모든 섹션 CRC를 검증하고 압축 해제를 시도하며 pack을 보관하지 않음.

쓰기:

```c
sgpk_archive_write_desc desc = {
    sizeof(desc), SGPK_ARCHIVE_ABI_VERSION, "out.sgpk",
    1 /* Balanced */, SGPK_CONTENT_ALL, 0 /* 기본 1 MiB */
};
sgpk_archive_writer* writer = NULL;
sgpk_archive_writer_open(&desc, &writer, &error);

sgpk_structure_desc input = {
    sizeof(input), SGPK_ARCHIVE_ABI_VERSION,
    "demo", {0, 0, 0}, {2, 2, 2},
    palette_count, palette, grid,
    liquid_count, liquids,
    block_entity_count, block_entities,
    SGPK_EDITION_BEDROCK, 0, "source:pack",
    container_count, containers
};
sgpk_archive_writer_write_structure(writer, &input, 0 /* Stream */, &error);
uint64_t bytes = 0;
sgpk_archive_writer_finish(writer, &bytes, &error);
sgpk_archive_writer_close(writer);
```

- `sgpk_archive_writer_write_structure`는 인코딩 `0=Stream`, `1=Smallest`, `2=Flat`을 지원; 입력 그리드, 팔레트, NBT, 아이템 데이터는 호출 동안 빌려 쓰며 반환 후 해제 가능.
- `sgpk_archive_writer_begin_chunks` + `sgpk_archive_chunk_sink_write`로 청크 단위 쓰기; 액체, 블록 엔티티, 컨테이너를 붙인 뒤 `commit` 가능; 중간에 `close`로 커밋하지 않으면 아카이브 `finish`가 실패.
- `sgpk_archive_writer_finish`는 같은 디렉터리의 임시 파일과 원자적 교체를 사용; 실패해도 기존 목표를 파괴하지 않음.
- 이전 `sgpk_writer_add` / `sgpk_writer_add_ex`는 여전히 사용 가능하지만 입력을 복사; v2를 우선 사용 권장.

## 버전

```c
uint32_t    sgpk_format_major(void);   /* 1 */
uint32_t    sgpk_format_minor(void);   /* 2 */
const char* sgpk_version_string(void); /* "SGPK 1.5.0" */
```

바인딩 계층은 초기화 시 `sgpk_format_major() == 1`을 확인하는 것이 좋습니다.
