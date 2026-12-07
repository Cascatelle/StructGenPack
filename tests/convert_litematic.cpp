// SPDX-License-Identifier: AGPL-3.0-or-later
// 本文件编译/链接 LitematicaBE（AGPL-3.0）的 .litematic/.mcstructure 实现；
// SGPK 核心库（src/、include/）为 MIT，见 NOTICE。
// 把 .litematic 转成 .sgpk，并做逐格回读校验。
//
//   sgpk_convert <in.litematic> <out.sgpk>
//
// 只做投影存档转换：保留 Java 方块名与属性（属性按字符串类型保存），
// 空中格记 -1；SGPK 调色板 0 号强制为默认（空气）。

#include "LitematicaBE/core/schematic/LitematicFile.h"
#include "sgpk/SgpkFormat.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace sch  = litematicabe::core::schematic;
namespace sgpk = litematicabe::core::sgpk;

bool isAir(std::string_view name) {
    return name == "minecraft:air" || name == "minecraft:cave_air" || name == "minecraft:void_air";
}

sgpk::PaletteItem toSgpkItem(sch::PaletteEntry const& entry) {
    sgpk::PaletteItem item;
    item.name = entry.name;
    for (auto const& [key, value] : entry.properties) {
        sgpk::StateEntry state;
        state.key   = key;
        state.value = value;
        state.type  = 8; // 字符串；litematic 属性本身没有类型
        item.states.push_back(std::move(state));
    }
    return item;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) {
        std::printf("usage: sgpk_convert <in.litematic> <out.sgpk>\n");
        return 2;
    }
    auto const input  = std::filesystem::path(argv[1]);
    auto const output = std::filesystem::path(argv[2]);

    sch::LitematicFile file;
    auto const readError = sch::readLitematic(input, file);
    if (!readError.ok()) {
        std::printf("[FAIL] read litematic: %s\n", readError.message.c_str());
        return 1;
    }
    if (file.regions.empty()) {
        std::printf("[FAIL] no regions\n");
        return 1;
    }

    std::vector<sgpk::StructureInput> structures;
    std::uint64_t totalCells = 0;
    std::uint64_t totalFilled = 0;

    for (std::size_t regionIndex = 0; regionIndex < file.regions.size(); ++regionIndex) {
        auto const& region = file.regions[regionIndex];
        if (region.size[0] <= 0 || region.size[1] <= 0 || region.size[2] <= 0) {
            std::printf("[FAIL] region %zu has non-positive size\n", regionIndex);
            return 1;
        }
        sgpk::StructureInput structure;
        structure.name = region.name.empty() ? file.name : region.name;
        if (file.regions.size() > 1) structure.name += "-" + std::to_string(regionIndex);
        for (int axis = 0; axis < 3; ++axis) {
            structure.min[axis]  = region.position[axis];
            structure.size[axis] = region.size[axis];
        }
        auto const volume = static_cast<std::size_t>(region.size[0]) * region.size[1] * region.size[2];
        structure.grid.assign(volume, -1);

        // 调色板 0 号必须是默认（空气）。
        std::vector<std::size_t> oldToNew(region.palette.size(), 0);
        std::size_t airIndex = region.palette.size();
        for (std::size_t i = 0; i < region.palette.size(); ++i) {
            if (isAir(region.palette[i].name)) {
                airIndex = i;
                break;
            }
        }
        if (airIndex == region.palette.size()) {
            std::printf("[FAIL] palette has no air entry\n");
            return 1;
        }
        structure.palette.push_back(toSgpkItem(region.palette[airIndex]));
        for (std::size_t i = 0; i < region.palette.size(); ++i) {
            if (i == airIndex) continue;
            oldToNew[i] = structure.palette.size();
            structure.palette.push_back(toSgpkItem(region.palette[i]));
        }

        auto const sizeY = region.size[1];
        auto const sizeZ = region.size[2];
        bool const walked = sch::forEachBlock(region, [&](sch::BlockRef const& ref) {
            auto const x = ref.x - region.position[0];
            auto const y = ref.y - region.position[1];
            auto const z = ref.z - region.position[2];
            if (x < 0 || x >= region.size[0] || y < 0 || y >= sizeY || z < 0 || z >= sizeZ) return true;
            auto const newIndex = oldToNew[ref.paletteIndex];
            if (newIndex == 0) return true;
            structure.grid[static_cast<std::size_t>(x) * sizeY * sizeZ
                           + static_cast<std::size_t>(y) * sizeZ + static_cast<std::size_t>(z)] =
                static_cast<std::int32_t>(newIndex);
            return true;
        });
        if (!walked) {
            std::printf("[FAIL] region %zu block walk failed\n", regionIndex);
            return 1;
        }
        totalCells += volume;
        for (auto const value : structure.grid) {
            if (value >= 0) ++totalFilled;
        }
        structures.push_back(std::move(structure));
    }

    std::size_t bytes = 0;
    auto const  writeError = sgpk::writeSgpk(output, structures, {}, &bytes);
    if (!writeError.ok()) {
        std::printf("[FAIL] write sgpk: %s\n", writeError.message.c_str());
        return 1;
    }

    // 回读校验：网格与调色板逐项对拍。
    sgpk::Reader reader;
    auto const  openError = reader.open(output);
    if (!openError.ok()) {
        std::printf("[FAIL] reopen: %s\n", openError.message.c_str());
        return 1;
    }
    std::size_t mismatches = 0;
    for (std::size_t index = 0; index < structures.size(); ++index) {
        std::vector<std::int32_t> decoded;
        if (!reader.decode(index, decoded).ok() || decoded != structures[index].grid) {
            ++mismatches;
            continue;
        }
        for (std::size_t p = 0; p < structures[index].palette.size(); ++p) {
            auto const* item = reader.paletteItem(index, p);
            if (item == nullptr || item->name != structures[index].palette[p].name) ++mismatches;
        }
    }
    if (mismatches != 0) {
        std::printf("[FAIL] %zu structures mismatch after reopen\n", mismatches);
        return 1;
    }

    std::printf("litematic=%llu B  sgpk=%zu B  regions=%zu  cells=%llu  filled=%llu  roundtrip=OK\n",
                static_cast<unsigned long long>(std::filesystem::file_size(input)), bytes, structures.size(),
                static_cast<unsigned long long>(totalCells),
                static_cast<unsigned long long>(totalFilled));
    return 0;
}
