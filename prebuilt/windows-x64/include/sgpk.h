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

/* 打开文件。成功返回句柄；失败返回 NULL，并把错误写入 *out_error（可为 NULL）。 */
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

/* 版本信息（便于 FFI 绑定自检）。 */
uint32_t sgpk_format_major(void);
uint32_t sgpk_format_minor(void);
const char* sgpk_version_string(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SGPK_H */
