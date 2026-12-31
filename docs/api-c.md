# C ABI 参考

头文件：[`include/sgpk.h`](../include/sgpk.h)。所有函数按 C 链接导出，返回 `0` 表示成功。

## 约定

- 结构体/字符串指针的生命周期：`sgpk_reader` 返回的指针归该 reader，关闭后失效；
  `sgpk_structure_data` 内的指针归该结构，调用 `sgpk_free_structure` 后失效。
- 错误信息：打开类函数通过 `const char** out_error` 返回；其余函数用 `sgpk_last_error(reader)`
  （writer 用 `sgpk_writer_last_error(writer)`）。
- 线程：同一 reader/writer 不要跨线程并发调用；不同句柄互不影响。
- 写入器 `sgpk_writer_add` 会复制所有输入（字符串、网格、附加层、方块实体字节），
  返回后调用方可以立即释放自己的数据。

## 读取：分步随机访问

```c
typedef struct sgpk_structure_info {
    const char* name;    /* UTF-8，归 reader 所有 */
    int32_t     min[3];
    int32_t     size[3];
    uint64_t    cells;   /* 非默认格数 */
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

| 函数 | 说明 |
|---|---|
| `sgpk_open(path, &error)` | 打开文件，成功返回句柄 |
| `sgpk_close(reader)` | 关闭并释放 |
| `sgpk_last_error(reader)` | 最近一次失败原因；`NULL` 时取全局最近错误 |
| `sgpk_structure_count(reader)` | 结构数 |
| `sgpk_structure_at(reader, index, &info)` | 取结构头 |
| `sgpk_palette_count(reader, index)` | 调色板项数 |
| `sgpk_palette_at(reader, index, paletteIndex, &item)` | 取调色板项 |
| `sgpk_decode_grid(reader, index, out)` | 解码满网格到调用方 `int32_t` 数组（长度为 `size` 体积，`-1` = 默认） |

附加层与方块实体：

| 函数 | 说明 |
|---|---|
| `sgpk_liquid_count(reader, index)` / `sgpk_liquid_at(...)` | 附加层条目（`cell`、`palette_id`） |
| `sgpk_block_entity_count(reader, index)` / `sgpk_block_entity_at(...)` | 方块实体（`cell`、NBT 字节、长度） |

完整读取示例：

```c
sgpk_reader* reader = sgpk_open("sample.sgpk", &error);
for (size_t i = 0; i < sgpk_structure_count(reader); ++i) {
    sgpk_structure_info info;
    sgpk_structure_at(reader, i, &info);

    size_t volume = (size_t)info.size[0] * info.size[1] * info.size[2];
    int32_t* grid = (int32_t*)malloc(volume * sizeof(int32_t));
    sgpk_decode_grid(reader, i, grid);
    /* grid[x*sizeY*sizeZ + y*sizeZ + z]，-1 = 默认方块 */

    sgpk_palette_item item;
    sgpk_palette_at(reader, i, 0, &item);
    free(grid);
}
sgpk_close(reader);
```

## 读取：一次拿整个结构

```c
typedef struct sgpk_structure_data {
    sgpk_structure_info  info;
    uint32_t             palette_count;
    sgpk_palette_item*   palette;
    int32_t*             grid;      /* -1 = 默认 */
    uint32_t             liquid_count;
    sgpk_liquid*         liquids;
    uint32_t             block_entity_count;
    sgpk_block_entity*   block_entities;
    void*                internal;  /* 不要访问 */
} sgpk_structure_data;

int  sgpk_load(const char* path, size_t structure_index,
               sgpk_structure_data* out, const char** out_error);
void sgpk_free_structure(sgpk_structure_data* data);
```

`sgpk_load` 打开文件、解码指定结构并返回全部内容，成功后 `out` 由调用方
`sgpk_free_structure` 释放；失败返回非 0，`*out_error` 指向原因。

## 写入：直接创建 .sgpk

```c
typedef struct sgpk_structure_input {
    const char*       name;          /* 可为 NULL */
    int32_t           min[3];
    int32_t           size[3];
    uint32_t          palette_count;
    const sgpk_palette_item* palette; /* 0 号应为默认方块 */
    const int32_t*    grid;           /* size 体积；NULL 视为全默认 */
    uint32_t          liquid_count;
    const sgpk_liquid* liquids;
    uint32_t          block_entity_count;
    const sgpk_block_entity* block_entities;
} sgpk_structure_input;
```

| 函数 | 说明 |
|---|---|
| `sgpk_writer_create(path, &error)` | 创建写入器（此时还不落盘） |
| `sgpk_writer_add(writer, &input, &error)` | 追加一个结构，可多次调用 |
| `sgpk_writer_finish(writer, &error)` | 编码并写文件；只能成功调用一次 |
| `sgpk_writer_bytes(writer)` | 写完后的文件字节数 |
| `sgpk_writer_last_error(writer)` | 最近错误 |
| `sgpk_writer_destroy(writer)` | 释放 |

示例：

```c
sgpk_writer* writer = sgpk_writer_create("out.sgpk", &error);
sgpk_writer_add(writer, &input, &error);
sgpk_writer_finish(writer, &error);
printf("wrote %llu bytes\n", (unsigned long long)sgpk_writer_bytes(writer));
sgpk_writer_destroy(writer);
```

## 内容掩码（加载/保存选择）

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

- 旧 `sgpk_open` 等价于 `sgpk_open_ex(path, SGPK_CONTENT_DEFAULT, ...)`；
- 未请求的方块实体/物品段不解析、不驻留内存，对应 getter 返回 0；
- 方块始终加载（掩码为 0 时仍可读 palette/grid）；
- 写入掩码关闭的内容即使结构体里填了也不写，输出可等价 1.1 精简文件。

## 1.2：版本方言与容器物品

读取：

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

`sgpk_item` 里的 `id` / `data` 归 reader 所有。旧文件没有这些段时：
edition 返回 0、container_count 返回 0。

写入（不改变旧结构体，新增扩展结构体）：

```c
typedef struct sgpk_container_input {
    uint64_t cell; uint32_t item_count; const sgpk_item* items;
} sgpk_container_input;

typedef struct sgpk_structure_input_ex {
    /* 与 sgpk_structure_input 相同的前 10 个字段 */
    ...
    uint8_t edition; uint32_t edition_version; const char* source_pack;
    uint32_t container_count; const sgpk_container_input* containers;
} sgpk_structure_input_ex;

int sgpk_writer_add_ex(sgpk_writer*, const sgpk_structure_input_ex*, const char** out_error);
```

`sgpk_writer_add_ex` 与 `sgpk_writer_add` 用法一致；不填扩展字段时输出与 1.1 等价。

## C ABI v2：归档、按需视图与流式写入（1.5.0）

旧函数全部保留。新代码使用 `sgpk_archive_*` 与 `sgpk_archive_writer_*`：

```c
typedef struct sgpk_archive_open_desc {
    uint32_t struct_size;   /* sizeof(sgpk_archive_open_desc) */
    uint32_t abi_version;   /* SGPK_ARCHIVE_ABI_VERSION */
    const char* path;       /* 与 memory 二选一 */
    const uint8_t* memory;
    size_t memory_size;
    uint32_t content;       /* SGPK_CONTENT_*；0 表示仅元数据 */
    uint32_t integrity;     /* 0=OnAccess，1=Full */
    uint64_t pack_cache_bytes;
} sgpk_archive_open_desc;

sgpk_status sgpk_archive_open(const sgpk_archive_open_desc* desc,
                              sgpk_archive** out, sgpk_error* error);
```

- 每个请求结构以 `struct_size` 和 `abi_version == 2` 校验；后续版本只追加字段。
- `sgpk_status` 为 0 成功；错误同时写入调用方的 `sgpk_error`（固定消息缓冲），
  不再依赖线程局部 `last_error`。
- `sgpk_archive_open` 默认只读元数据；`Integrity::OnAccess` 不读取 pack。
  内存打开借用 `memory`，调用方须保证其在归档存活期间有效。
- `sgpk_archive_palette` 返回 `sgpk_palette_span`（`items + count`）；
  `sgpk_archive_liquids` / `block_entities` / `containers` 返回连续视图 + 数量。
  所有指针归归档所有，关闭后失效。
- `sgpk_archive_decode_grid(archive, index, out, cell_count, error)` 写入调用方缓冲区，
  `cell_count` 必须等于 `size.x*size.y*size.z`。
- `sgpk_archive_visit_chunks` 用回调逐 16³ 区块消费，回调返回非 0 可提前停止。
- `sgpk_archive_verify` 校验全部段 CRC 并试解压，不保留 pack。

写入：

```c
sgpk_archive_write_desc desc = {
    sizeof(desc), SGPK_ARCHIVE_ABI_VERSION, "out.sgpk",
    1 /* Balanced */, SGPK_CONTENT_ALL, 0 /* 默认 1 MiB */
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

- `sgpk_archive_writer_write_structure` 支持编码 `0=Stream`、`1=Smallest`、`2=Flat`；
  输入网格、调色板、NBT、物品数据在调用期间借用，返回后可以释放。
- `sgpk_archive_writer_begin_chunks` + `sgpk_archive_chunk_sink_write` 逐区块写入，
  可附加液体、方块实体、容器后 `commit`；中途 `close` 未提交会使归档 `finish` 失败。
- `sgpk_archive_writer_finish` 使用同目录临时文件和原子替换；失败不破坏已有目标。
- 旧 `sgpk_writer_add` / `sgpk_writer_add_ex` 仍可用，但会复制输入；优先使用 v2。

## 版本

```c
uint32_t    sgpk_format_major(void);   /* 1 */
uint32_t    sgpk_format_minor(void);   /* 2 */
const char* sgpk_version_string(void); /* "SGPK 1.5.0" */
```

绑定层建议在初始化时检查 `sgpk_format_major() == 1`。
