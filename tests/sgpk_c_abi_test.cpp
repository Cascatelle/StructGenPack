#include "sgpk.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

int checks = 0;
int failures = 0;

void check(bool condition, char const* what) {
    ++checks;
    if (condition) return;
    ++failures;
    std::fputs("[FAIL] ", stdout);
    std::fputs(what, stdout);
    std::fputs("\n", stdout);
}

void testCAbi(std::filesystem::path const& dir) {
    static char const* const kKeys[] = {"weirdo_direction", "upside_down_bit"};
    static char const* const kValues[] = {"2", "1"};
    static sgpk_state states[] = {{kKeys[0], kValues[0], 3}, {kKeys[1], kValues[1], 1}};
    static sgpk_palette_item palette[] = {
        {"minecraft:air", 0, nullptr},
        {"minecraft:stone", 0, nullptr},
        {"minecraft:oak_stairs", 2, states},
    };
    std::vector<std::int32_t> grid(2 * 2 * 2, -1);
    grid[0] = 1;
    grid[3] = 2;
    grid[7] = 1;
    std::vector<std::uint8_t> nbt{1, 2, 3, 4};
    std::vector<sgpk_block_entity> entities{{0, nbt.data(), static_cast<uint32_t>(nbt.size())}};
    sgpk_item item{};
    item.slot = 1;
    item.id = "minecraft:stone";
    item.count = 2;
    item.damage = 0;
    sgpk_container_input container{};
    container.cell = 0;
    container.item_count = 1;
    container.items = &item;

    sgpk_structure_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.abi_version = SGPK_ARCHIVE_ABI_VERSION;
    desc.name = "c-demo";
    desc.size[0] = 2;
    desc.size[1] = 2;
    desc.size[2] = 2;
    desc.palette_count = 3;
    desc.palette = palette;
    desc.grid = grid.data();
    desc.block_entity_count = 1;
    desc.block_entities = entities.data();
    desc.container_count = 1;
    desc.containers = &container;
    desc.edition = SGPK_EDITION_BEDROCK;
    desc.edition_version = 42;
    desc.source_pack = "demo:pack";

    auto const path = (dir / "c-abi.sgpk").string();
    sgpk_archive_write_desc writeState{};
    writeState.struct_size = sizeof(writeState);
    writeState.abi_version = SGPK_ARCHIVE_ABI_VERSION;
    writeState.path = path.c_str();
    writeState.compression = 2;
    writeState.content = SGPK_CONTENT_ALL;
    sgpk_error error{};
    sgpk_archive_writer* writer = nullptr;
    check(sgpk_archive_writer_open(&writeState, &writer, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 创建写入器");
    if (writer == nullptr) return;
    check(sgpk_archive_writer_write_structure(writer, &desc, 1, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 写入结构");
    uint64_t bytes = 0;
    check(sgpk_archive_writer_finish(writer, &bytes, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 完成写入");
    check(bytes == sgpk_archive_writer_bytes(writer), "C ABI v2 写入字节数");
    sgpk_archive_writer_close(writer);

    sgpk_archive_open_desc openState{};
    openState.struct_size = sizeof(openState);
    openState.abi_version = SGPK_ARCHIVE_ABI_VERSION;
    openState.path = path.c_str();
    openState.content = SGPK_CONTENT_ALL;
    openState.integrity = 1;
    sgpk_archive* archive = nullptr;
    check(sgpk_archive_open(&openState, &archive, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 打开归档");
    if (archive == nullptr) return;
    check(sgpk_archive_structure_count(archive) == 1, "C ABI v2 结构数");
    sgpk_structure_info_view info{};
    check(sgpk_archive_structure_at(archive, 0, &info, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 结构头");
    check(info.name.size == 6 && std::string(info.name.data, info.name.size) == "c-demo",
          "C ABI v2 结构名视图");
    sgpk_structure_meta meta{};
    check(sgpk_archive_structure_meta(archive, 0, &meta, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 版本方言");
    check(meta.edition == SGPK_EDITION_BEDROCK && meta.edition_version == 42,
          "C ABI v2 版本方言值");
    sgpk_palette_span palettes{};
    check(sgpk_archive_palette(archive, 0, &palettes, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 调色板跨度");
    check(palettes.count == 3 && palettes.items[2].state_count == 2, "C ABI v2 调色板内容");
    sgpk_block_entity_view const* entitiesOut = nullptr;
    size_t entityCount = 0;
    check(sgpk_archive_block_entities(archive, 0, &entitiesOut, &entityCount, &error)
              == SGPK_ARCHIVE_OK,
          "C ABI v2 方块实体跨度");
    check(entityCount == 1 && entitiesOut[0].nbt_size == 4, "C ABI v2 方块实体内容");
    sgpk_container_view const* containersOut = nullptr;
    size_t containerCount = 0;
    check(sgpk_archive_containers(archive, 0, &containersOut, &containerCount, &error)
              == SGPK_ARCHIVE_OK,
          "C ABI v2 容器跨度");
    check(containerCount == 1 && containersOut[0].item_count == 1
              && containersOut[0].items[0].count == 2,
          "C ABI v2 容器内容");
    std::vector<std::int32_t> decoded(grid.size(), -99);
    check(sgpk_archive_decode_grid(archive, 0, decoded.data(), decoded.size(), &error)
              == SGPK_ARCHIVE_OK,
          "C ABI v2 解码网格");
    check(decoded == grid, "C ABI v2 网格一致");
    size_t visited = 0;
    auto visitor = [](const sgpk_chunk_view* chunk, void* user) {
        (void)chunk;
        *static_cast<size_t*>(user) += 1;
        return 0;
    };
    check(sgpk_archive_visit_chunks(archive, 0, visitor, &visited, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 访问区块");
    check(visited == 1, "C ABI v2 区块数");
    check(sgpk_archive_verify(archive, &error) == SGPK_ARCHIVE_OK, "C ABI v2 verify");
    sgpk_archive_close(archive);

    auto bad = openState;
    bad.abi_version = 999;
    archive = nullptr;
    check(sgpk_archive_open(&bad, &archive, &error) == SGPK_ARCHIVE_INVALID_ARGUMENT,
          "C ABI v2 拒绝错误 ABI 版本");
    check(error.code == SGPK_ARCHIVE_INVALID_ARGUMENT && error.message[0] != '\0',
          "C ABI v2 错误出参");

    auto const chunkPathString = (dir / "c-abi-chunks.sgpk").string();
    writeState.path = chunkPathString.c_str();
    check(sgpk_archive_writer_open(&writeState, &writer, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 创建区块写入器");
    if (writer == nullptr) return;
    auto chunk = desc;
    chunk.block_entity_count = 0;
    chunk.block_entities = nullptr;
    chunk.container_count = 0;
    chunk.containers = nullptr;
    sgpk_archive_chunk_sink* sink = nullptr;
    check(sgpk_archive_writer_begin_chunks(writer, &chunk, &sink, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 开始区块写入");
    if (sink != nullptr) {
        int32_t origin[3] = {0, 0, 0};
        uint8_t size[3] = {2, 2, 2};
        check(sgpk_archive_chunk_sink_write(sink, origin, size, grid.data(), grid.size(), &error)
                  == SGPK_ARCHIVE_OK,
              "C ABI v2 写入区块");
        check(sgpk_archive_chunk_sink_commit(sink, &error) == SGPK_ARCHIVE_OK,
              "C ABI v2 提交区块结构");
        sgpk_archive_chunk_sink_close(sink);
    }
    check(sgpk_archive_writer_finish(writer, &bytes, &error) == SGPK_ARCHIVE_OK,
          "C ABI v2 完成区块写入");
    sgpk_archive_writer_close(writer);
}

} // namespace

int main() {
    auto const dir = std::filesystem::temp_directory_path() / "sgpk_c_abi_test";
    std::error_code error;
    std::filesystem::remove_all(dir, error);
    std::filesystem::create_directories(dir, error);
    testCAbi(dir);
    std::string summary = std::to_string(checks) + " 项检查，失败 " + std::to_string(failures) + " 项\n";
    std::fputs(summary.c_str(), stdout);
    if (failures == 0) {
        std::fputs("[ok] SGPK C ABI v2 回归全部通过\n", stdout);
        return 0;
    }
    return 1;
}
