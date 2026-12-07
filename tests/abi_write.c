/* C ABI 完整往返：直接创建 .sgpk（写入器）→ 一次性读取（sgpk_load）
 * 并校验调色板、网格、附加层、方块实体。 */
#include "sgpk.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

static void expect(int condition, const char* message) {
    if (!condition) {
        printf("[FAIL] %s\n", message);
        ++failures;
    }
}

int main(void) {
    const char* path = "abi_roundtrip.sgpk";

    sgpk_state stone_states[1] = {"variant", "smooth", 8};
    sgpk_palette_item palette[2];
    palette[0].name = "minecraft:air";
    palette[0].state_count = 0;
    palette[0].states = NULL;
    palette[1].name = "minecraft:stone";
    palette[1].state_count = 1;
    palette[1].states = stone_states;

    int32_t grid[8] = {0, -1, -1, 1, -1, 1, -1, 0};
    sgpk_liquid liquid[1] = {{1, 1}};
    unsigned char nbt[4] = {0x0A, 0x00, 0x00, 0x00};
    sgpk_block_entity entity[1] = {{4, nbt, 4}};

    sgpk_structure_input input;
    memset(&input, 0, sizeof(input));
    input.name = "abi";
    input.size[0] = 2;
    input.size[1] = 2;
    input.size[2] = 2;
    input.palette_count = 2;
    input.palette = palette;
    input.grid = grid;
    input.liquid_count = 1;
    input.liquids = liquid;
    input.block_entity_count = 1;
    input.block_entities = entity;

    const char* error = NULL;
    sgpk_writer* writer = sgpk_writer_create(path, &error);
    expect(writer != NULL, "writer_create");
    if (writer == NULL) {
        printf("error: %s\n", error ? error : "?");
        return 1;
    }
    expect(sgpk_writer_add(writer, &input, &error) == 0, "writer_add");
    expect(sgpk_writer_finish(writer, &error) == 0, "writer_finish");
    if (!sgpk_writer_bytes(writer)) {
        printf("[FAIL] writer_bytes: %s\n", sgpk_writer_last_error(writer));
        ++failures;
    }
    sgpk_writer_destroy(writer);

    sgpk_structure_data data;
    if (sgpk_load(path, 0, &data, &error) != 0) {
        printf("[FAIL] sgpk_load: %s\n", error ? error : "?");
        return 1;
    }
    expect(strcmp(data.info.name, "abi") == 0, "structure name");
    expect(data.info.size[0] == 2 && data.info.size[1] == 2 && data.info.size[2] == 2, "size");
    expect(data.palette_count == 2, "palette count");
    expect(data.palette[1].state_count == 1, "palette state count");
    expect(strcmp(data.palette[1].states[0].key, "variant") == 0, "palette state key");
    expect(strcmp(data.palette[1].states[0].value, "smooth") == 0, "palette state value");
    expect(data.grid[0] == -1 && data.grid[3] == 1 && data.grid[5] == 1 && data.grid[7] == -1, "grid values");
    expect(data.liquid_count == 1 && data.liquids[0].cell == 1 && data.liquids[0].palette_id == 1,
           "liquids");
    expect(data.block_entity_count == 1 && data.block_entities[0].cell == 4
               && data.block_entities[0].nbt_size == 4
               && data.block_entities[0].nbt[0] == 0x0A,
           "block entities");
    sgpk_free_structure(&data);

    /* 旧式分步读取：附加层/方块实体 getter 也要能用。 */
    sgpk_reader* reader = sgpk_open(path, &error);
    expect(reader != NULL, "sgpk_open");
    if (reader != NULL) {
        sgpk_liquid got_liquid;
        sgpk_block_entity got_entity;
        expect(sgpk_liquid_count(reader, 0) == 1, "liquid_count");
        expect(sgpk_liquid_at(reader, 0, 0, &got_liquid) == 0 && got_liquid.cell == 1,
               "liquid_at");
        expect(sgpk_block_entity_count(reader, 0) == 1, "block_entity_count");
        expect(sgpk_block_entity_at(reader, 0, 0, &got_entity) == 0
                   && got_entity.cell == 4 && got_entity.nbt_size == 4,
               "block_entity_at");
        sgpk_close(reader);
    }
    remove(path);

    printf(failures == 0 ? "[ok] C ABI write/load roundtrip passed\n" : "[FAIL] %d checks failed\n",
           failures);
    return failures == 0 ? 0 : 1;
}
