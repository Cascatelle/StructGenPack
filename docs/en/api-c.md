# C ABI Reference

Header: [`include/sgpk.h`](../../include/sgpk.h). All functions are exported with C linkage and return `0` on success.

## Conventions

- Lifetimes of struct/string pointers: pointers returned by `sgpk_reader` belong to that reader and become invalid after it is closed; pointers inside `sgpk_structure_data` belong to that structure and become invalid after calling `sgpk_free_structure`.
- Error messages: open-style functions return them through `const char** out_error`; other functions use `sgpk_last_error(reader)` (writers use `sgpk_writer_last_error(writer)`).
- Threading: do not call the same reader/writer concurrently from different threads; different handles do not affect each other.
- The writer's `sgpk_writer_add` copies all inputs (strings, grids, auxiliary layers, block-entity bytes); the caller can free its own data immediately after it returns.

## Reading: Stepwise Random Access

```c
typedef struct sgpk_structure_info {
    const char* name;    /* UTF-8, owned by the reader */
    int32_t     min[3];
    int32_t     size[3];
    uint64_t    cells;   /* non-default cell count */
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

| Function | Description |
|---|---|
| `sgpk_open(path, &error)` | Open a file; returns a handle on success |
| `sgpk_close(reader)` | Close and free |
| `sgpk_last_error(reader)` | Reason for the most recent failure; when `NULL`, returns the global most recent error |
| `sgpk_structure_count(reader)` | Number of structures |
| `sgpk_structure_at(reader, index, &info)` | Get a structure header |
| `sgpk_palette_count(reader, index)` | Number of palette items |
| `sgpk_palette_at(reader, index, paletteIndex, &item)` | Get a palette item |
| `sgpk_decode_grid(reader, index, out)` | Decode the full grid into the caller's `int32_t` array (length = volume of `size`, `-1` = default) |

Auxiliary layers and block entities:

| Function | Description |
|---|---|
| `sgpk_liquid_count(reader, index)` / `sgpk_liquid_at(...)` | Auxiliary layer entries (`cell`, `palette_id`) |
| `sgpk_block_entity_count(reader, index)` / `sgpk_block_entity_at(...)` | Block entities (`cell`, NBT bytes, length) |

Full read example:

```c
sgpk_reader* reader = sgpk_open("sample.sgpk", &error);
for (size_t i = 0; i < sgpk_structure_count(reader); ++i) {
    sgpk_structure_info info;
    sgpk_structure_at(reader, i, &info);

    size_t volume = (size_t)info.size[0] * info.size[1] * info.size[2];
    int32_t* grid = (int32_t*)malloc(volume * sizeof(int32_t));
    sgpk_decode_grid(reader, i, grid);
    /* grid[x*sizeY*sizeZ + y*sizeZ + z], -1 = default block */

    sgpk_palette_item item;
    sgpk_palette_at(reader, i, 0, &item);
    free(grid);
}
sgpk_close(reader);
```

## Reading: Fetch the Whole Structure at Once

```c
typedef struct sgpk_structure_data {
    sgpk_structure_info  info;
    uint32_t             palette_count;
    sgpk_palette_item*   palette;
    int32_t*             grid;      /* -1 = default */
    uint32_t             liquid_count;
    sgpk_liquid*         liquids;
    uint32_t             block_entity_count;
    sgpk_block_entity*   block_entities;
    void*                internal;  /* do not access */
} sgpk_structure_data;

int  sgpk_load(const char* path, size_t structure_index,
               sgpk_structure_data* out, const char** out_error);
void sgpk_free_structure(sgpk_structure_data* data);
```

`sgpk_load` opens the file, decodes the specified structure and returns all of its content; on success `out` is released by the caller with `sgpk_free_structure`; on failure it returns non-zero and `*out_error` points to the reason.

## Writing: Create a .sgpk Directly

```c
typedef struct sgpk_structure_input {
    const char*       name;          /* may be NULL */
    int32_t           min[3];
    int32_t           size[3];
    uint32_t          palette_count;
    const sgpk_palette_item* palette; /* entry 0 should be the default block */
    const int32_t*    grid;           /* volume of size; NULL means all default */
    uint32_t          liquid_count;
    const sgpk_liquid* liquids;
    uint32_t          block_entity_count;
    const sgpk_block_entity* block_entities;
} sgpk_structure_input;
```

| Function | Description |
|---|---|
| `sgpk_writer_create(path, &error)` | Create a writer (nothing is written to disk yet) |
| `sgpk_writer_add(writer, &input, &error)` | Append one structure; may be called multiple times |
| `sgpk_writer_finish(writer, &error)` | Encode and write the file; can only succeed once |
| `sgpk_writer_bytes(writer)` | File size in bytes after writing |
| `sgpk_writer_last_error(writer)` | Most recent error |
| `sgpk_writer_destroy(writer)` | Free |

Example:

```c
sgpk_writer* writer = sgpk_writer_create("out.sgpk", &error);
sgpk_writer_add(writer, &input, &error);
sgpk_writer_finish(writer, &error);
printf("wrote %llu bytes\n", (unsigned long long)sgpk_writer_bytes(writer));
sgpk_writer_destroy(writer);
```

## Content Masks (Load/Save Selection)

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

- The legacy `sgpk_open` is equivalent to `sgpk_open_ex(path, SGPK_CONTENT_DEFAULT, ...)`;
- Block-entity/item sections that were not requested are not parsed and not kept in memory; the corresponding getters return 0;
- Blocks are always loaded (palette/grid remain readable even when the mask is 0);
- Content disabled by the write mask is not written even if filled in the structure struct; the output can be equivalent to a 1.1 lean file.

## 1.2: Version Dialect and Container Items

Reading:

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

`id` / `data` inside `sgpk_item` are owned by the reader. When old files lack these sections:
edition returns 0 and container_count returns 0.

Writing (the old structs are unchanged; extended structs are added):

```c
typedef struct sgpk_container_input {
    uint64_t cell; uint32_t item_count; const sgpk_item* items;
} sgpk_container_input;

typedef struct sgpk_structure_input_ex {
    /* the first 10 fields are the same as in sgpk_structure_input */
    ...
    uint8_t edition; uint32_t edition_version; const char* source_pack;
    uint32_t container_count; const sgpk_container_input* containers;
} sgpk_structure_input_ex;

int sgpk_writer_add_ex(sgpk_writer*, const sgpk_structure_input_ex*, const char** out_error);
```

`sgpk_writer_add_ex` is used the same way as `sgpk_writer_add`; when the extended fields are left empty, the output is equivalent to 1.1.

## C ABI v2: Archive, On-Demand Views, and Streaming Writes (1.5.0)

All old functions are retained. New code uses `sgpk_archive_*` and `sgpk_archive_writer_*`:

```c
typedef struct sgpk_archive_open_desc {
    uint32_t struct_size;   /* sizeof(sgpk_archive_open_desc) */
    uint32_t abi_version;   /* SGPK_ARCHIVE_ABI_VERSION */
    const char* path;       /* one of path or memory */
    const uint8_t* memory;
    size_t memory_size;
    uint32_t content;       /* SGPK_CONTENT_*; 0 means metadata only */
    uint32_t integrity;     /* 0=OnAccess, 1=Full */
    uint64_t pack_cache_bytes;
} sgpk_archive_open_desc;

sgpk_status sgpk_archive_open(const sgpk_archive_open_desc* desc,
                              sgpk_archive** out, sgpk_error* error);
```

- Every request struct is validated with `struct_size` and `abi_version == 2`; later versions only append fields.
- `sgpk_status` is 0 on success; errors are also written into the caller's `sgpk_error` (fixed message buffer), no longer relying on a thread-local `last_error`.
- `sgpk_archive_open` reads only metadata by default; `Integrity::OnAccess` does not read packs.
  Opening from memory borrows `memory`; the caller must keep it valid for as long as the archive lives.
- `sgpk_archive_palette` returns `sgpk_palette_span` (`items + count`);
  `sgpk_archive_liquids` / `block_entities` / `containers` return contiguous views + count.
  All pointers are owned by the archive and become invalid after closing.
- `sgpk_archive_decode_grid(archive, index, out, cell_count, error)` writes into the caller's buffer;
  `cell_count` must equal `size.x*size.y*size.z`.
- `sgpk_archive_visit_chunks` consumes 16³ chunks one at a time via a callback; returning non-zero from the callback stops early.
- `sgpk_archive_verify` verifies all section CRCs and attempts decompression without retaining packs.

Writing:

```c
sgpk_archive_write_desc desc = {
    sizeof(desc), SGPK_ARCHIVE_ABI_VERSION, "out.sgpk",
    1 /* Balanced */, SGPK_CONTENT_ALL, 0 /* default 1 MiB */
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

- `sgpk_archive_writer_write_structure` supports encodings `0=Stream`, `1=Smallest`, `2=Flat`;
  input grids, palettes, NBT, and item data are borrowed for the duration of the call and may be freed after it returns.
- `sgpk_archive_writer_begin_chunks` + `sgpk_archive_chunk_sink_write` write chunk by chunk;
  liquids, block entities, and containers can be attached before `commit`; closing without committing in between makes the archive's `finish` fail.
- `sgpk_archive_writer_finish` uses a temporary file in the same directory and atomic replacement; failure does not damage an existing target.
- The old `sgpk_writer_add` / `sgpk_writer_add_ex` still work, but copy their inputs; prefer the v2 API.

## Versions

```c
uint32_t    sgpk_format_major(void);   /* 1 */
uint32_t    sgpk_format_minor(void);   /* 2 */
const char* sgpk_version_string(void); /* "SGPK 1.5.0" */
```

Binding layers are advised to check `sgpk_format_major() == 1` during initialization.
