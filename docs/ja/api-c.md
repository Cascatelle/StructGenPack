# C ABI リファレンス

ヘッダー：[`include/sgpk.h`](../../include/sgpk.h)。すべての関数は C リンクでエクスポートされ、`0` を返すと成功です。

## 規約

- 構造体/文字列ポインタのライフタイム：`sgpk_reader` が返すポインタはその reader に属し、閉じると無効になります；
  `sgpk_structure_data` 内のポインタはその構造物に属し、`sgpk_free_structure` を呼ぶと無効になります。
- エラーメッセージ：オープン系の関数は `const char** out_error` で返します；その他の関数は `sgpk_last_error(reader)`
  （writer は `sgpk_writer_last_error(writer)`）を使います。
- スレッド：同じ reader/writer を複数スレッドから同時に呼び出さないでください；異なるハンドルは互いに影響しません。
- 書き込み側の `sgpk_writer_add` はすべての入力（文字列、グリッド、追加レイヤー、ブロックエンティティのバイト列）をコピーするので、
  戻った後、呼び出し側は自身のデータをすぐに解放できます。

## 読み取り：段階的なランダムアクセス

```c
typedef struct sgpk_structure_info {
    const char* name;    /* UTF-8、reader が所有 */
    int32_t     min[3];
    int32_t     size[3];
    uint64_t    cells;   /* 既定以外のセル数 */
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

| 関数 | 説明 |
|---|---|
| `sgpk_open(path, &error)` | ファイルを開き、成功したらハンドルを返す |
| `sgpk_close(reader)` | 閉じて解放する |
| `sgpk_last_error(reader)` | 直近の失敗理由；`NULL` の場合はグローバルの直近エラーを取得 |
| `sgpk_structure_count(reader)` | 構造物の数 |
| `sgpk_structure_at(reader, index, &info)` | 構造物ヘッダーを取得 |
| `sgpk_palette_count(reader, index)` | パレット項目数 |
| `sgpk_palette_at(reader, index, paletteIndex, &item)` | パレット項目を取得 |
| `sgpk_decode_grid(reader, index, out)` | フルグリッドを呼び出し側の `int32_t` 配列（長さは `size` の体積、`-1` = 既定）へデコードする |

追加レイヤーとブロックエンティティ：

| 関数 | 説明 |
|---|---|
| `sgpk_liquid_count(reader, index)` / `sgpk_liquid_at(...)` | 追加レイヤー項目（`cell`、`palette_id`） |
| `sgpk_block_entity_count(reader, index)` / `sgpk_block_entity_at(...)` | ブロックエンティティ（`cell`、NBT バイト列、長さ） |

完全な読み取り例：

```c
sgpk_reader* reader = sgpk_open("sample.sgpk", &error);
for (size_t i = 0; i < sgpk_structure_count(reader); ++i) {
    sgpk_structure_info info;
    sgpk_structure_at(reader, i, &info);

    size_t volume = (size_t)info.size[0] * info.size[1] * info.size[2];
    int32_t* grid = (int32_t*)malloc(volume * sizeof(int32_t));
    sgpk_decode_grid(reader, i, grid);
    /* grid[x*sizeY*sizeZ + y*sizeZ + z]、-1 = 既定ブロック */

    sgpk_palette_item item;
    sgpk_palette_at(reader, i, 0, &item);
    free(grid);
}
sgpk_close(reader);
```

## 読み取り：構造物全体を一度に取得

```c
typedef struct sgpk_structure_data {
    sgpk_structure_info  info;
    uint32_t             palette_count;
    sgpk_palette_item*   palette;
    int32_t*             grid;      /* -1 = 既定 */
    uint32_t             liquid_count;
    sgpk_liquid*         liquids;
    uint32_t             block_entity_count;
    sgpk_block_entity*   block_entities;
    void*                internal;  /* アクセスしないこと */
} sgpk_structure_data;

int  sgpk_load(const char* path, size_t structure_index,
               sgpk_structure_data* out, const char** out_error);
void sgpk_free_structure(sgpk_structure_data* data);
```

`sgpk_load` はファイルを開き、指定した構造物をデコードしてすべての内容を返します。成功すると `out` は呼び出し側が
`sgpk_free_structure` で解放します；失敗すると非 0 を返し、`*out_error` が理由を指します。

## 書き込み：.sgpk を直接作成

```c
typedef struct sgpk_structure_input {
    const char*       name;          /* NULL 可 */
    int32_t           min[3];
    int32_t           size[3];
    uint32_t          palette_count;
    const sgpk_palette_item* palette; /* 0 番は既定ブロックであるべき */
    const int32_t*    grid;           /* size の体積；NULL はすべて既定とみなす */
    uint32_t          liquid_count;
    const sgpk_liquid* liquids;
    uint32_t          block_entity_count;
    const sgpk_block_entity* block_entities;
} sgpk_structure_input;
```

| 関数 | 説明 |
|---|---|
| `sgpk_writer_create(path, &error)` | 書き込み側を作成する（この時点ではまだディスクに出力しない） |
| `sgpk_writer_add(writer, &input, &error)` | 構造物を追加する。複数回呼び出し可能 |
| `sgpk_writer_finish(writer, &error)` | エンコードしてファイルに書き込む；成功呼び出しは 1 回のみ |
| `sgpk_writer_bytes(writer)` | 書き込み後のファイルバイト数 |
| `sgpk_writer_last_error(writer)` | 直近のエラー |
| `sgpk_writer_destroy(writer)` | 解放する |

例：

```c
sgpk_writer* writer = sgpk_writer_create("out.sgpk", &error);
sgpk_writer_add(writer, &input, &error);
sgpk_writer_finish(writer, &error);
printf("wrote %llu bytes\n", (unsigned long long)sgpk_writer_bytes(writer));
sgpk_writer_destroy(writer);
```

## コンテンツマスク（読み込み/保存の選択）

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

- 旧 `sgpk_open` は `sgpk_open_ex(path, SGPK_CONTENT_DEFAULT, ...)` と同等です；
- 要求されていないブロックエンティティ/物品セクションは解析されず、メモリに常駐せず、対応する getter は 0 を返します；
- ブロックは常に読み込まれます（マスクが 0 でも palette/grid を読めます）；
- 書き込みマスクで無効にされた内容は、構造体に値が入っていても書き込まれません；出力は 1.1 と同等の簡素化ファイルになります。

## 1.2：バージョンダイアレクトとコンテナ物品

読み取り：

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

`sgpk_item` の `id` / `data` は reader に属します。古いファイルにこれらのセクションがない場合：
edition は 0、container_count は 0 を返します。

書き込み（古い構造体は変更せず、拡張構造体を追加）：

```c
typedef struct sgpk_container_input {
    uint64_t cell; uint32_t item_count; const sgpk_item* items;
} sgpk_container_input;

typedef struct sgpk_structure_input_ex {
    /* sgpk_structure_input と同じ先頭 10 フィールド */
    ...
    uint8_t edition; uint32_t edition_version; const char* source_pack;
    uint32_t container_count; const sgpk_container_input* containers;
} sgpk_structure_input_ex;

int sgpk_writer_add_ex(sgpk_writer*, const sgpk_structure_input_ex*, const char** out_error);
```

`sgpk_writer_add_ex` の使い方は `sgpk_writer_add` と同じです；拡張フィールドを埋めなければ、出力は 1.1 と同等です。

## C ABI v2：アーカイブ、オンデマンドビュー、ストリーミング書き込み（1.5.0）

旧関数はすべて残っています。新しいコードは `sgpk_archive_*` と `sgpk_archive_writer_*` を使います：

```c
typedef struct sgpk_archive_open_desc {
    uint32_t struct_size;   /* sizeof(sgpk_archive_open_desc) */
    uint32_t abi_version;   /* SGPK_ARCHIVE_ABI_VERSION */
    const char* path;       /* path と memory のどちらか一方 */
    const uint8_t* memory;
    size_t memory_size;
    uint32_t content;       /* SGPK_CONTENT_*；0 はメタデータのみ */
    uint32_t integrity;     /* 0=OnAccess、1=Full */
    uint64_t pack_cache_bytes;
} sgpk_archive_open_desc;

sgpk_status sgpk_archive_open(const sgpk_archive_open_desc* desc,
                              sgpk_archive** out, sgpk_error* error);
```

- 各リクエスト構造体は `struct_size` と `abi_version == 2` で検証されます；以降のバージョンはフィールドを追加するだけです。
- `sgpk_status` は 0 で成功です；エラーは同時に呼び出し側の `sgpk_error`（固定メッセージバッファー）に書き込まれ、
  スレッドローカルの `last_error` に依存しなくなります。
- `sgpk_archive_open` は既定でメタデータのみを読みます；`Integrity::OnAccess` は pack を読みません。
  メモリオープンは `memory` を借用するため、呼び出し側はアーカイブが生きている間、それが有効であることを保証する必要があります。
- `sgpk_archive_palette` は `sgpk_palette_span`（`items + count`）を返します；
  `sgpk_archive_liquids` / `block_entities` / `containers` は連続ビュー + 個数を返します。
  すべてのポインタはアーカイブに属し、閉じると無効になります。
- `sgpk_archive_decode_grid(archive, index, out, cell_count, error)` は呼び出し側のバッファーに書き込みます；
  `cell_count` は `size.x*size.y*size.z` に等しくなければなりません。
- `sgpk_archive_visit_chunks` はコールバックで 16³ チャンクごとに消費します；コールバックが非 0 を返すと途中で停止できます。
- `sgpk_archive_verify` はすべてのセクションの CRC を検証し、展開を試みます；pack は保持しません。

書き込み：

```c
sgpk_archive_write_desc desc = {
    sizeof(desc), SGPK_ARCHIVE_ABI_VERSION, "out.sgpk",
    1 /* Balanced */, SGPK_CONTENT_ALL, 0 /* 既定 1 MiB */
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

- `sgpk_archive_writer_write_structure` はエンコード `0=Stream`、`1=Smallest`、`2=Flat` をサポートします；
  入力グリッド、パレット、NBT、物品データは呼び出し中だけ借用され、戻った後に解放できます。
- `sgpk_archive_writer_begin_chunks` + `sgpk_archive_chunk_sink_write` でチャンクごとに書き込み、
  液体、ブロックエンティティ、コンテナを付加してから `commit` できます；途中で `close` してコミットしないと、アーカイブの `finish` が失敗します。
- `sgpk_archive_writer_finish` は同じディレクトリの一時ファイルとアトミック置換を使います；失敗しても既存のターゲットを壊しません。
- 旧 `sgpk_writer_add` / `sgpk_writer_add_ex` は引き続き使えますが、入力をコピーします；v2 を優先してください。

## バージョン

```c
uint32_t    sgpk_format_major(void);   /* 1 */
uint32_t    sgpk_format_minor(void);   /* 2 */
const char* sgpk_version_string(void); /* "SGPK 1.5.0" */
```

バインディング層は初期化時に `sgpk_format_major() == 1` を確認することを推奨します。
