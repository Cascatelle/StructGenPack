/* SGPK 投影存档格式：稳定的 C ABI（静态库 libsgpk / sgpk.lib）。
 *
 * 目的：让 C/C++、Python(ctypes)、JS(FFI/WASM)、Rust(bindgen/FFI)、Go(cgo) 等
 * 用同一套 ABI 解析 .sgpk，不需要各自复刻格式细节。
 *
 * 约定：
 *   - 所有返回的 const char* / 数组指针归 reader 所有，reader 关闭后失效。
 *   - 所有函数返回 0 表示成功，非 0 表示失败；失败原因用 sgpk_last_error 取。
 *   - 线程安全：一个 reader 不要跨线程并发调用；不同 reader 互不影响。
 */
#ifndef SGPK_H
#define SGPK_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sgpk_reader sgpk_reader;

typedef struct sgpk_structure_info {
    const char* name;    /* UTF-8，归 reader 所有 */
    int32_t     min[3];  /* 结构最小角（世界坐标） */
    int32_t     size[3]; /* 结构尺寸 */
    uint64_t    cells;   /* 非默认格数 */
    uint32_t    chunks;  /* 16³ 区块数 */
} sgpk_structure_info;

typedef struct sgpk_state {
    const char* key;   /* UTF-8 */
    const char* value; /* UTF-8 */
    uint8_t     type;  /* 1=Byte, 3=Int, 8=String（沿用 NBT 类型号） */
} sgpk_state;

typedef struct sgpk_palette_item {
    const char*       name;        /* UTF-8 */
    uint32_t          state_count; /* states 数组长度 */
    const sgpk_state* states;      /* 归 reader 所有 */
} sgpk_palette_item;

/* 内容掩码：控制加载/保存哪些可选内容。方块始终加载。 */
#define SGPK_CONTENT_BLOCKS          (1u << 0)
#define SGPK_CONTENT_BLOCK_ENTITIES  (1u << 1)
#define SGPK_CONTENT_ITEMS           (1u << 2)
#define SGPK_CONTENT_ENTITIES        (1u << 3)
#define SGPK_CONTENT_DEFAULT         (SGPK_CONTENT_BLOCKS | SGPK_CONTENT_BLOCK_ENTITIES | SGPK_CONTENT_ITEMS)
#define SGPK_CONTENT_ALL             (SGPK_CONTENT_DEFAULT | SGPK_CONTENT_ENTITIES)

/* 打开文件。成功返回句柄；失败返回 NULL，并把错误写入 *out_error（可为 NULL）。 */
/* 带内容掩码打开；旧 sgpk_open 等价于 SGPK_CONTENT_DEFAULT。 */
sgpk_reader* sgpk_open_ex(const char* path, uint32_t content_mask, const char** out_error);
/* 文件里实际加载的内容位。 */
uint32_t     sgpk_content_mask(const sgpk_reader* reader);
sgpk_reader* sgpk_open(const char* path, const char** out_error);
void         sgpk_close(sgpk_reader* reader);

/* 最近一次失败原因；reader 为 NULL 时返回全局最近错误。 */
const char* sgpk_last_error(const sgpk_reader* reader);

size_t sgpk_structure_count(const sgpk_reader* reader);
int    sgpk_structure_at(const sgpk_reader* reader, size_t index, sgpk_structure_info* out);

size_t sgpk_palette_count(const sgpk_reader* reader, size_t structure_index);
int    sgpk_palette_at(const sgpk_reader* reader, size_t structure_index, size_t palette_index,
                       sgpk_palette_item* out);

/* 解码一个结构的满网格（x·sizeY·sizeZ + y·sizeZ + z），-1 表示默认。
 * out_grid 必须有 size[0]*size[1]*size[2] 个 int32。 */
int sgpk_decode_grid(const sgpk_reader* reader, size_t structure_index, int32_t* out_grid);


/* ───────────────────────── 附加层 / 方块实体（读取） ───────────────────────── */

typedef struct sgpk_liquid {
    uint32_t cell;       /* 结构线性下标 */
    uint32_t palette_id; /* 指向该结构调色板 */
} sgpk_liquid;

typedef struct sgpk_block_entity {
    uint64_t       cell;     /* 结构线性下标 */
    const uint8_t* nbt;      /* 原始 NBT 字节，归 reader 所有 */
    uint32_t       nbt_size;
} sgpk_block_entity;

size_t sgpk_liquid_count(const sgpk_reader* reader, size_t structure_index);
int    sgpk_liquid_at(const sgpk_reader* reader, size_t structure_index, size_t index, sgpk_liquid* out);

size_t sgpk_block_entity_count(const sgpk_reader* reader, size_t structure_index);
int    sgpk_block_entity_at(const sgpk_reader* reader, size_t structure_index, size_t index,
                            sgpk_block_entity* out);

/* ───────────────────────── 一次取用整个结构（直接使用） ───────────────────────── */

/* 由 sgpk_load 分配、sgpk_free_structure 释放（包括内部所有字符串/数组）。 */
typedef struct sgpk_structure_data {
    sgpk_structure_info  info;
    uint32_t             palette_count;
    sgpk_palette_item*   palette;   /* 每项 states 归本结构所有 */
    int32_t*             grid;      /* info.size 体积，-1 = 默认 */
    uint32_t             liquid_count;
    sgpk_liquid*         liquids;
    uint32_t             block_entity_count;
    sgpk_block_entity*   block_entities;
    void*                internal;  /* 不要访问 */
} sgpk_structure_data;

/* 打开文件并一次性解码指定结构；成功返回 0，*out 由调用方 free。 */
int  sgpk_load(const char* path, size_t structure_index, sgpk_structure_data* out,
               const char** out_error);
void sgpk_free_structure(sgpk_structure_data* data);

/* ───────────────────────── 直接创建 SGPK（写入） ───────────────────────── */

typedef struct sgpk_writer sgpk_writer;

/* 写入一个结构需要的数据；指针内容在 add 时复制，调用返回后即可释放。 */
typedef struct sgpk_structure_input {
    const char*       name;          /* UTF-8，可为 NULL */
    int32_t           min[3];
    int32_t           size[3];
    uint32_t          palette_count;
    const sgpk_palette_item* palette; /* 0 号应为默认方块（空气） */
    const int32_t*    grid;           /* size 体积；NULL 视为全默认 */
    uint32_t          liquid_count;
    const sgpk_liquid* liquids;
    uint32_t          block_entity_count;
    const sgpk_block_entity* block_entities; /* nbt 字节会被复制 */
} sgpk_structure_input;

/* 创建写入器；finish 时写文件。成功返回句柄，失败返回 NULL。 */
sgpk_writer* sgpk_writer_create(const char* path, const char** out_error);
int          sgpk_writer_add(sgpk_writer* writer, const sgpk_structure_input* structure,
                             const char** out_error);
int          sgpk_writer_finish(sgpk_writer* writer, const char** out_error);
/* 写入掩码：关闭某类内容后，即使结构体里填了也不写。默认 SGPK_CONTENT_ALL。 */
void         sgpk_writer_set_content_mask(sgpk_writer* writer, uint32_t content_mask);
void         sgpk_writer_destroy(sgpk_writer* writer);
const char*  sgpk_writer_last_error(const sgpk_writer* writer);
uint64_t     sgpk_writer_bytes(const sgpk_writer* writer);


/* ───────────────────────── 1.2：版本方言与容器物品（读取） ───────────────────────── */

typedef enum sgpk_edition {
    SGPK_EDITION_UNKNOWN = 0,
    SGPK_EDITION_JAVA    = 1,
    SGPK_EDITION_BEDROCK = 2,
} sgpk_edition;

/* 物品视图：id / data 归 reader 所有；写入时指针内容会被复制。 */
typedef struct sgpk_item {
    uint32_t       slot;
    const char*    id;
    uint16_t       count;
    uint16_t       damage;
    const uint8_t* data;
    uint32_t       data_size;
} sgpk_item;

uint8_t     sgpk_structure_edition(const sgpk_reader* reader, size_t structure_index);
uint32_t    sgpk_structure_edition_version(const sgpk_reader* reader, size_t structure_index);
const char* sgpk_structure_source_pack(const sgpk_reader* reader, size_t structure_index);

size_t sgpk_container_count(const sgpk_reader* reader, size_t structure_index);
/* 取第 index 个容器：cell 与物品数。 */
int sgpk_container_at(const sgpk_reader* reader, size_t structure_index, size_t index,
                      uint64_t* cell, uint32_t* item_count);
/* 取容器里的第 item_index 个物品。 */
int sgpk_container_item_at(const sgpk_reader* reader, size_t structure_index, size_t container_index,
                           size_t item_index, sgpk_item* out);

/* ───────────────────────── 1.2：写入扩展（不改变旧结构体） ───────────────────────── */

typedef struct sgpk_container_input {
    uint64_t        cell;
    uint32_t        item_count;
    const sgpk_item* items;
} sgpk_container_input;

typedef struct sgpk_structure_input_ex {
    /* 与 sgpk_structure_input 相同的前缀 */
    const char*       name;
    int32_t           min[3];
    int32_t           size[3];
    uint32_t          palette_count;
    const sgpk_palette_item* palette;
    const int32_t*    grid;
    uint32_t          liquid_count;
    const sgpk_liquid* liquids;
    uint32_t          block_entity_count;
    const sgpk_block_entity* block_entities;
    /* 1.2 扩展 */
    uint8_t           edition;          /* sgpk_edition */
    uint32_t          edition_version;
    const char*       source_pack;      /* 可为 NULL */
    uint32_t          container_count;
    const sgpk_container_input* containers;
} sgpk_structure_input_ex;

int sgpk_writer_add_ex(sgpk_writer* writer, const sgpk_structure_input_ex* structure,
                       const char** out_error);

/* ───────────────────────── C ABI v2：归档与按需视图 ───────────────────────── */

#define SGPK_ARCHIVE_ABI_VERSION 2u
#define SGPK_ARCHIVE_OK 0
#define SGPK_ARCHIVE_INVALID_ARGUMENT 1
#define SGPK_ARCHIVE_NOT_FOUND 2
#define SGPK_ARCHIVE_CONTENT_NOT_REQUESTED 3
#define SGPK_ARCHIVE_IO 4
#define SGPK_ARCHIVE_CORRUPT 5
#define SGPK_ARCHIVE_UNSUPPORTED_VERSION 6
#define SGPK_ARCHIVE_OUT_OF_MEMORY 7

typedef int32_t sgpk_status;

typedef struct sgpk_error {
    int32_t  code;
    char     message[256];
    uint64_t file_offset;
    size_t   structure;
} sgpk_error;

typedef struct sgpk_string_view {
    const char* data;
    size_t      size;
} sgpk_string_view;

typedef struct sgpk_state_view {
    sgpk_string_view key;
    sgpk_string_view value;
    uint8_t          type;
} sgpk_state_view;

typedef struct sgpk_palette_view {
    sgpk_string_view         name;
    const sgpk_state_view*   states;
    size_t                   state_count;
} sgpk_palette_view;

typedef struct sgpk_palette_span {
    const sgpk_palette_view* items;
    size_t                   count;
} sgpk_palette_span;

typedef struct sgpk_structure_info_view {
    sgpk_string_view name;
    int32_t          min[3];
    int32_t          size[3];
    uint64_t         cells;
    uint32_t         chunks;
} sgpk_structure_info_view;

typedef struct sgpk_structure_meta {
    uint8_t          edition;
    uint32_t         edition_version;
    sgpk_string_view source_pack;
} sgpk_structure_meta;

typedef struct sgpk_item_view {
    uint32_t         slot;
    sgpk_string_view id;
    uint16_t         count;
    uint16_t         damage;
    const uint8_t*   data;
    size_t           data_size;
} sgpk_item_view;

typedef struct sgpk_container_view {
    uint64_t               cell;
    const sgpk_item_view*  items;
    size_t                 item_count;
} sgpk_container_view;

typedef struct sgpk_block_entity_view {
    uint64_t       cell;
    const uint8_t* nbt;
    size_t         nbt_size;
} sgpk_block_entity_view;

typedef struct sgpk_chunk_view {
    int32_t          origin[3];
    uint8_t          size[3];
    const uint32_t*  cells;
    size_t           cell_count;
} sgpk_chunk_view;

typedef int (*sgpk_chunk_fn)(const sgpk_chunk_view* chunk, void* user);

typedef struct sgpk_archive sgpk_archive;

typedef struct sgpk_archive_open_desc {
    uint32_t       struct_size;
    uint32_t       abi_version;
    const char*    path;
    const uint8_t* memory;
    size_t         memory_size;
    uint32_t       content;
    uint32_t       integrity;
    uint64_t       pack_cache_bytes;
} sgpk_archive_open_desc;

sgpk_status sgpk_archive_open(const sgpk_archive_open_desc* desc, sgpk_archive** out,
                              sgpk_error* error);
void        sgpk_archive_close(sgpk_archive* archive);
size_t      sgpk_archive_structure_count(const sgpk_archive* archive);
size_t      sgpk_archive_pack_count(const sgpk_archive* archive);
sgpk_status sgpk_archive_structure_at(const sgpk_archive* archive, size_t index,
                                      sgpk_structure_info_view* out, sgpk_error* error);
sgpk_status sgpk_archive_structure_meta(const sgpk_archive* archive, size_t index,
                                        sgpk_structure_meta* out, sgpk_error* error);
sgpk_status sgpk_archive_palette(const sgpk_archive* archive, size_t index,
                                 sgpk_palette_span* out, sgpk_error* error);
sgpk_status sgpk_archive_liquids(const sgpk_archive* archive, size_t index,
                                 const sgpk_liquid** out, size_t* count, sgpk_error* error);
sgpk_status sgpk_archive_block_entities(const sgpk_archive* archive, size_t index,
                                        const sgpk_block_entity_view** out, size_t* count,
                                        sgpk_error* error);
sgpk_status sgpk_archive_containers(const sgpk_archive* archive, size_t index,
                                    const sgpk_container_view** out, size_t* count,
                                    sgpk_error* error);
sgpk_status sgpk_archive_decode_grid(const sgpk_archive* archive, size_t index,
                                     int32_t* out_grid, size_t cell_count, sgpk_error* error);
sgpk_status sgpk_archive_visit_chunks(const sgpk_archive* archive, size_t index,
                                      sgpk_chunk_fn visitor, void* user, sgpk_error* error);
sgpk_status sgpk_archive_verify(const sgpk_archive* archive, sgpk_error* error);

typedef struct sgpk_archive_writer sgpk_archive_writer;

typedef struct sgpk_archive_write_desc {
    uint32_t    struct_size;
    uint32_t    abi_version;
    const char* path;
    uint32_t    compression;
    uint32_t    content;
    uint64_t    pack_target;
} sgpk_archive_write_desc;

typedef struct sgpk_structure_desc {
    uint32_t                  struct_size;
    uint32_t                  abi_version;
    const char*               name;
    int32_t                   min[3];
    int32_t                   size[3];
    uint32_t                  palette_count;
    const sgpk_palette_item*  palette;
    const int32_t*            grid;
    uint32_t                  liquid_count;
    const sgpk_liquid*        liquids;
    uint32_t                  block_entity_count;
    const sgpk_block_entity*  block_entities;
    uint8_t                   edition;
    uint32_t                  edition_version;
    const char*               source_pack;
    uint32_t                  container_count;
    const sgpk_container_input* containers;
} sgpk_structure_desc;

sgpk_status sgpk_archive_writer_open(const sgpk_archive_write_desc* desc,
                                     sgpk_archive_writer** out, sgpk_error* error);
sgpk_status sgpk_archive_writer_write_structure(sgpk_archive_writer* writer,
                                                const sgpk_structure_desc* structure,
                                                uint32_t encoding, sgpk_error* error);
sgpk_status sgpk_archive_writer_finish(sgpk_archive_writer* writer, uint64_t* out_bytes,
                                       sgpk_error* error);
void        sgpk_archive_writer_close(sgpk_archive_writer* writer);
uint64_t    sgpk_archive_writer_bytes(const sgpk_archive_writer* writer);

typedef struct sgpk_archive_chunk_sink sgpk_archive_chunk_sink;

sgpk_status sgpk_archive_writer_begin_chunks(sgpk_archive_writer* writer,
                                             const sgpk_structure_desc* structure,
                                             sgpk_archive_chunk_sink** out, sgpk_error* error);
sgpk_status sgpk_archive_chunk_sink_write(sgpk_archive_chunk_sink* sink, const int32_t origin[3],
                                          const uint8_t size[3], const int32_t* cells,
                                          size_t cell_count, sgpk_error* error);
sgpk_status sgpk_archive_chunk_sink_liquids(sgpk_archive_chunk_sink* sink,
                                            const sgpk_liquid* liquids, uint32_t count,
                                            sgpk_error* error);
sgpk_status sgpk_archive_chunk_sink_block_entities(sgpk_archive_chunk_sink* sink,
                                                   const sgpk_block_entity* entities, uint32_t count,
                                                   sgpk_error* error);
sgpk_status sgpk_archive_chunk_sink_containers(sgpk_archive_chunk_sink* sink,
                                               const sgpk_container_input* containers,
                                               uint32_t count, sgpk_error* error);
sgpk_status sgpk_archive_chunk_sink_commit(sgpk_archive_chunk_sink* sink, sgpk_error* error);
void        sgpk_archive_chunk_sink_close(sgpk_archive_chunk_sink* sink);

/* 版本信息（便于 FFI 绑定自检）。 */
uint32_t sgpk_format_major(void);
uint32_t sgpk_format_minor(void);
const char* sgpk_version_string(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SGPK_H */
