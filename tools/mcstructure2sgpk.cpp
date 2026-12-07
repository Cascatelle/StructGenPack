// SPDX-License-Identifier: AGPL-3.0-or-later
// 本文件编译/链接 LitematicaBE（AGPL-3.0）的 .litematic/.mcstructure 实现；
// SGPK 核心库（src/、include/）为 MIT，见 NOTICE。
// 把 Bedrock .mcstructure 转成 .sgpk（SGPK 1.1），供 CALL 导出等工具使用。
//
//   mcstructure2sgpk <in.mcstructure> <out.sgpk>
//
// 附加层映射到 SGPK 液体段；方块实体内容当前不保留（CALL 只在 NBT 里存数量）。

#include "LitematicaBE/core/nbt/NbtTag.h"
#include "LitematicaBE/core/schematic/McstructureFile.h"
#include "sgpk/SgpkFormat.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace nb   = litematicabe::core::nbt;
namespace sch  = litematicabe::core::schematic;
namespace sgpk = litematicabe::core::sgpk;

bool isAirName(std::string_view name) {
    return name == "minecraft:air" || name == "minecraft:cave_air" || name == "minecraft:void_air"
        || name == "minecraft:structure_void";
}

sgpk::StateEntry stateOf(std::string const& key, nb::Tag const& tag) {
    sgpk::StateEntry state;
    state.key = key;
    switch (tag.type) {
    case nb::TagType::Byte:
        state.value = std::to_string(static_cast<int>(tag.intValue));
        state.type  = 1;
        break;
    case nb::TagType::Short:
        state.value = std::to_string(tag.intValue);
        state.type  = 2;
        break;
    case nb::TagType::Long:
        state.value = std::to_string(tag.intValue);
        state.type  = 4;
        break;
    case nb::TagType::String:
        state.value = tag.stringValue;
        state.type  = 8;
        break;
    case nb::TagType::Int:
    default:
        state.value = std::to_string(tag.intValue);
        state.type  = 3;
        break;
    }
    return state;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: mcstructure2sgpk <in.mcstructure> <out.sgpk>\n");
        return 2;
    }
    sch::McstructureFile file;
    auto const readError = sch::readMcstructure(std::filesystem::path(argv[1]), file);
    if (!readError.ok()) {
        std::fprintf(stderr, "read mcstructure: %s\n", readError.message.c_str());
        return 1;
    }
    if (file.size[0] <= 0 || file.size[1] <= 0 || file.size[2] <= 0 || file.palette.empty()) {
        std::fprintf(stderr, "invalid mcstructure\n");
        return 1;
    }

    std::size_t airIndex = file.palette.size();
    for (std::size_t i = 0; i < file.palette.size(); ++i) {
        if (isAirName(file.palette[i].renderName) || isAirName(file.palette[i].name)) {
            airIndex = i;
            break;
        }
    }
    if (airIndex == file.palette.size()) {
        std::fprintf(stderr, "palette has no air entry\n");
        return 1;
    }

    sgpk::StructureInput structure;
    structure.name = "export";
    structure.size[0] = file.size[0];
    structure.size[1] = file.size[1];
    structure.size[2] = file.size[2];
    std::vector<std::uint32_t> remap(file.palette.size(), 0);
    auto push = [&](sch::McstructureFile::PaletteEntry const& entry) {
        sgpk::PaletteItem item;
        item.name = entry.name;
        if (entry.typedStates && entry.typedStates->isCompound()) {
            for (auto const& [key, value] : entry.typedStates->compound) {
                if (value) item.states.push_back(stateOf(key, *value));
            }
        }
        structure.palette.push_back(std::move(item));
    };
    push(file.palette[airIndex]);
    for (std::size_t i = 0; i < file.palette.size(); ++i) {
        if (i == airIndex) continue;
        remap[i] = static_cast<std::uint32_t>(structure.palette.size());
        push(file.palette[i]);
    }

    auto const volume = static_cast<std::size_t>(file.size[0]) * file.size[1] * file.size[2];
    structure.grid.assign(volume, -1);
    for (std::size_t i = 0; i < file.blocks.size() && i < volume; ++i) {
        auto const index = file.blocks[i];
        if (index < 0 || static_cast<std::size_t>(index) >= file.palette.size()) continue;
        if (static_cast<std::size_t>(index) == airIndex) continue;
        structure.grid[i] = static_cast<std::int32_t>(remap[static_cast<std::size_t>(index)]);
    }
    for (std::size_t i = 0; i < file.liquids.size() && i < volume; ++i) {
        auto const index = file.liquids[i];
        if (index < 0 || static_cast<std::size_t>(index) >= file.palette.size()) continue;
        structure.liquids.push_back(sgpk::LiquidEntry{static_cast<std::uint32_t>(i),
                                                      remap[static_cast<std::size_t>(index)]});
    }

    std::vector<sgpk::StructureInput> structures{std::move(structure)};
    std::size_t bytes = 0;
    auto const writeError = sgpk::writeSgpk(std::filesystem::path(argv[2]), structures, {}, &bytes);
    if (!writeError.ok()) {
        std::fprintf(stderr, "write sgpk: %s\n", writeError.message.c_str());
        return 1;
    }
    std::printf("mcstructure -> sgpk: %dx%dx%d, palette=%zu, liquids=%zu, %zu B\n", file.size[0],
                file.size[1], file.size[2], structures[0].palette.size(),
                structures[0].liquids.size(), bytes);
    return 0;
}
