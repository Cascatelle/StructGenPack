// SPDX-License-Identifier: AGPL-3.0-or-later
// 本文件编译/链接 LitematicaBE（AGPL-3.0）的 .litematic/.mcstructure 实现；
// SGPK 核心库（src/、include/）为 MIT，见 NOTICE。
// 把 .sgpk 转成 Bedrock .mcstructure（无压缩小端 NBT），供 CALL 等结构工具导入。
//
//   sgpk2mcstructure <in.sgpk> <out.mcstructure>
//
// 只取第一个结构；附加层与方块实体一并写入。

#include "LitematicaBE/core/nbt/NbtTag.h"
#include "LitematicaBE/core/nbt/NbtWriter.h"
#include "LitematicaBE/core/save/RegionScan.h"
#include "LitematicaBE/core/schematic/McstructureWriter.h"
#include "sgpk/SgpkFormat.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace nb   = litematicabe::core::nbt;
namespace save = litematicabe::core::save;
namespace sgm  = litematicabe::core::schematic;
namespace sgpk = litematicabe::core::sgpk;

nb::TagPtr stateTag(sgpk::StateEntry const& state) {
    switch (state.type) {
    case 1:
        return nb::makeByte(std::stoll(state.value));
    case 2:
        return nb::makeShort(std::stoll(state.value));
    case 4:
        return nb::makeLong(std::stoll(state.value));
    case 8:
        return nb::makeString(state.value);
    case 3:
    default:
        return nb::makeInt(std::stoll(state.value));
    }
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: sgpk2mcstructure <in.sgpk> <out.mcstructure>\n");
        return 2;
    }
    sgpk::Reader reader;
    auto const  openError = reader.open(std::filesystem::path(argv[1]));
    if (!openError.ok()) {
        std::fprintf(stderr, "open sgpk: %s\n", openError.message.c_str());
        return 1;
    }
    if (reader.structureCount() == 0) {
        std::fprintf(stderr, "sgpk has no structure\n");
        return 1;
    }
    if (reader.structureCount() > 1) {
        std::fprintf(stderr, "warning: %zu structures, using the first\n", reader.structureCount());
    }

    auto const info = reader.structure(0);
    std::vector<std::int32_t> grid;
    auto const decodeError = reader.decode(0, grid);
    if (!decodeError.ok()) {
        std::fprintf(stderr, "decode: %s\n", decodeError.message.c_str());
        return 1;
    }

    save::RegionScan scan;
    scan.sizeX = info.size[0];
    scan.sizeY = info.size[1];
    scan.sizeZ = info.size[2];
    scan.grid  = std::move(grid);
    scan.liquids.assign(scan.grid.size(), -1);
    for (std::size_t i = 0; i < reader.liquidCount(0); ++i) {
        auto const entry = reader.liquidAt(0, i);
        if (entry.cell < scan.liquids.size()) {
            scan.liquids[entry.cell] = static_cast<std::int32_t>(entry.paletteId);
        }
    }

    for (std::size_t p = 0;; ++p) {
        auto const* item = reader.paletteItem(0, p);
        if (item == nullptr) break;
        save::PaletteSlot slot;
        slot.name = item->name;
        if (!item->states.empty()) {
            auto states = nb::makeCompound();
            for (auto const& state : item->states) {
                nb::put(*states, state.key, stateTag(state));
            }
            slot.typedStates = std::move(states);
        }
        scan.palette.push_back(std::move(slot));
    }

    for (std::size_t i = 0; i < reader.blockEntityCount(0); ++i) {
        auto const view = reader.blockEntityAt(0, i);
        auto const parsed = nb::parse(view.nbt.data(), view.nbt.size(), nb::Endian::Big);
        if (parsed.ok()) {
            scan.blockEntities.emplace_back(view.cell, parsed.root);
        }
    }

    sgm::McstructureWriteOptions options;
    auto const build = sgm::buildMcstructure(scan, options);
    if (!build.ok()) {
        std::fprintf(stderr, "build mcstructure: %s\n", build.error.c_str());
        return 1;
    }
    std::ofstream out(std::filesystem::path(argv[2]), std::ios::binary);
    out.write(reinterpret_cast<char const*>(build.bytes.data()),
              static_cast<std::streamsize>(build.bytes.size()));
    if (!out) {
        std::fprintf(stderr, "write failed\n");
        return 1;
    }
    std::printf("sgpk -> mcstructure: %dx%dx%d, palette=%zu, entities=%zu, %zu B\n", scan.sizeX,
                scan.sizeY, scan.sizeZ, scan.palette.size(), scan.blockEntities.size(),
                build.bytes.size());
    return 0;
}
