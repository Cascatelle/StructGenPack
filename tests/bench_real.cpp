// SPDX-License-Identifier: AGPL-3.0-or-later
// 本文件编译/链接 LitematicaBE（AGPL-3.0）的 .litematic/.mcstructure 实现；
// SGPK 核心库（src/、include/）为 MIT，见 NOTICE。
// 真实蓝图性能基准：litematic 读取、SGPK 写入/读取、转换开销。
//
//   sgpk_bench_real <a.litematic> [iterations]
//
// 时间用 steady_clock，取多次平均；输出毫秒与吞吐。

#include "LitematicaBE/core/schematic/LitematicFile.h"
#include "LitematicaBE/core/schematic/LitematicWriter.h"
#include "sgpk/SgpkFormat.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace sch  = litematicabe::core::schematic;
namespace sgpk = litematicabe::core::sgpk;

bool isAir(std::string_view name) {
    return name == "minecraft:air" || name == "minecraft:cave_air" || name == "minecraft:void_air";
}

sgpk::PaletteItem toItem(sch::PaletteEntry const& entry) {
    sgpk::PaletteItem item;
    item.name = entry.name;
    for (auto const& [key, value] : entry.properties) {
        sgpk::StateEntry state;
        state.key   = key;
        state.value = value;
        state.type  = 8;
        item.states.push_back(std::move(state));
    }
    return item;
}

bool convert(sch::LitematicFile const& file, std::vector<sgpk::StructureInput>& out) {
    for (auto const& region : file.regions) {
        if (region.size[0] <= 0 || region.size[1] <= 0 || region.size[2] <= 0) return false;
        sgpk::StructureInput structure;
        structure.name = region.name.empty() ? file.name : region.name;
        for (int axis = 0; axis < 3; ++axis) {
            structure.min[axis]  = region.position[axis];
            structure.size[axis] = region.size[axis];
        }
        auto const volume = static_cast<std::size_t>(region.size[0]) * region.size[1] * region.size[2];
        structure.grid.assign(volume, -1);

        std::size_t airIndex = region.palette.size();
        for (std::size_t i = 0; i < region.palette.size(); ++i) {
            if (isAir(region.palette[i].name)) {
                airIndex = i;
                break;
            }
        }
        if (airIndex == region.palette.size()) return false;
        std::vector<std::size_t> remap(region.palette.size(), 0);
        structure.palette.push_back(toItem(region.palette[airIndex]));
        for (std::size_t i = 0; i < region.palette.size(); ++i) {
            if (i == airIndex) continue;
            remap[i] = structure.palette.size();
            structure.palette.push_back(toItem(region.palette[i]));
        }
        auto const sy = region.size[1];
        auto const sz = region.size[2];
        bool const ok = sch::forEachBlock(region, [&](sch::BlockRef const& ref) {
            auto const x = ref.x - region.position[0];
            auto const y = ref.y - region.position[1];
            auto const z = ref.z - region.position[2];
            if (x < 0 || x >= region.size[0] || y < 0 || y >= sy || z < 0 || z >= sz) return true;
            auto const index = remap[ref.paletteIndex];
            if (index == 0) return true;
            structure.grid[static_cast<std::size_t>(x) * sy * sz + static_cast<std::size_t>(y) * sz
                           + static_cast<std::size_t>(z)] = static_cast<std::int32_t>(index);
            return true;
        });
        if (!ok) return false;
        out.push_back(std::move(structure));
    }
    return !out.empty();
}

template <typename Fn>
double averageMs(int iterations, Fn&& fn) {
    using Clock = std::chrono::steady_clock;
    auto const start = Clock::now();
    for (int i = 0; i < iterations; ++i) fn(i);
    auto const end = Clock::now();
    return std::chrono::duration<double, std::milli>(end - start).count() / iterations;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::printf("usage: sgpk_bench_real <a.litematic> [iterations]\n");
        return 2;
    }
    auto const input      = std::filesystem::path(argv[1]);
    int const  iterations = argc > 2 ? std::max(1, _wtoi(argv[2])) : 20;

    sch::LitematicFile file;
    auto const t0 = std::chrono::steady_clock::now();
    auto const err = sch::readLitematic(input, file);
    auto const t1 = std::chrono::steady_clock::now();
    if (!err.ok()) {
        std::printf("[FAIL] read: %s\n", err.message.c_str());
        return 1;
    }
    auto const readMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    std::vector<sgpk::StructureInput> structures;
    auto const t2 = std::chrono::steady_clock::now();
    if (!convert(file, structures)) {
        std::printf("[FAIL] convert\n");
        return 1;
    }
    auto const t3 = std::chrono::steady_clock::now();
    auto const convertMs = std::chrono::duration<double, std::milli>(t3 - t2).count();

    std::uint64_t cells = 0, filled = 0;
    for (auto const& structure : structures) {
        cells += structure.volume();
        for (auto const value : structure.grid) {
            if (value >= 0) ++filled;
        }
    }

    auto const out = std::filesystem::temp_directory_path() / "sgpk_bench_real.sgpk";
    std::size_t bytes = 0;
    auto const  writeMs = averageMs(iterations, [&](int) {
        (void)sgpk::writeSgpk(out, structures, {}, &bytes);
    });

    auto const decodeMs = averageMs(iterations, [&](int) {
        sgpk::Reader reader;
        (void)reader.open(out);
        std::vector<std::int32_t> grid;
        for (std::size_t i = 0; i < structures.size(); ++i) (void)reader.decode(i, grid);
    });

    // 同数据写入 .litematic 的耗时（只取首个结构，多区域蓝图仅供参考）。
    sch::JavaRegion region;
    region.sizeX = structures[0].size[0];
    region.sizeY = structures[0].size[1];
    region.sizeZ = structures[0].size[2];
    for (auto const& item : structures[0].palette) {
        sch::JavaPaletteSlot slot;
        slot.name = item.name;
        for (auto const& state : item.states) {
            slot.properties.emplace_back(state.key, state.value);
        }
        region.palette.push_back(std::move(slot));
    }
    region.grid = structures[0].grid;
    region.totalBlocks = 0;
    for (auto const value : region.grid) {
        if (value >= 0) ++region.totalBlocks;
    }
    sch::LitematicWriteOptions writeOptions;
    writeOptions.name = "bench";
    auto const litematicWriteMs = averageMs(iterations, [&](int) {
        (void)sch::buildLitematic(region, writeOptions);
    });

    auto const litematicMs = averageMs(iterations, [&](int) {
        sch::LitematicFile copy;
        (void)sch::readLitematic(input, copy);
        std::uint64_t visited = 0;
        for (auto const& region : copy.regions) {
            (void)sch::forEachBlock(region, [&](sch::BlockRef const&) {
                ++visited;
                return true;
            });
        }
    });

    std::printf("file: litematic=%llu B  sgpk=%zu B  cells=%llu  filled=%llu  iterations=%d\n",
                static_cast<unsigned long long>(std::filesystem::file_size(input)), bytes,
                static_cast<unsigned long long>(cells), static_cast<unsigned long long>(filled), iterations);
    std::printf("  litematic 首次解析        %8.3f ms\n", readMs);
    std::printf("  litematic 读取+遍历(平均) %8.3f ms\n", litematicMs);
    std::printf("  转换(解析+建网格)         %8.3f ms\n", convertMs);
    std::printf("  SGPK 写入(平均)           %8.3f ms\n", writeMs);
    std::printf("  SGPK 打开+解码(平均)      %8.3f ms\n", decodeMs);
    std::printf("  litematic 写入(构建,平均) %8.3f ms\n", litematicWriteMs);
    std::printf("  cells/s: write=%.1fM  read=%.1fM\n", cells / writeMs / 1000.0,
                cells / decodeMs / 1000.0);
    return 0;
}
