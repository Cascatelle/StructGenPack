// SPDX-License-Identifier: AGPL-3.0-or-later
// 本文件编译/链接 LitematicaBE（AGPL-3.0）的 .litematic/.mcstructure 实现；
// SGPK 核心库（src/、include/）为 MIT，见 NOTICE。
// SGPK 压缩率基准（C++ 权威实现）：对一批极端形状比较 SGPK 与 litematic 口径。
//
//   sgpk_bench_shapes.exe
//
// litematic 口径 = 全局调色板定宽位打包 + deflate + 调色板字节，与插件侧近似一致。

#include "LitematicaBE/core/schematic/LitematicWriter.h"
#include "sgpk/SgpkFormat.h"
#include "sgpk/SgpkDetail.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace sgpk = litematicabe::core::sgpk;
namespace sch  = litematicabe::core::schematic;

sgpk::PaletteItem item(std::string name) {
    sgpk::PaletteItem out;
    out.name = std::move(name);
    return out;
}

struct Shape {
    std::string              name;
    std::vector<sgpk::PaletteItem> palette;
    std::int32_t             size[3]{};
    std::vector<std::int32_t> grid;
};

Shape makeSolid(std::string name, std::int32_t sx, std::int32_t sy, std::int32_t sz) {
    Shape shape;
    shape.name = std::move(name);
    shape.palette = {item("minecraft:air"), item("minecraft:stone")};
    shape.size[0] = sx;
    shape.size[1] = sy;
    shape.size[2] = sz;
    shape.grid.assign(static_cast<std::size_t>(sx) * sy * sz, 1);
    return shape;
}

Shape makeShell(std::int32_t size) {
    Shape shape;
    shape.name = "shell_64";
    shape.palette = {item("minecraft:air"), item("minecraft:stone_bricks"), item("minecraft:oak_planks")};
    shape.size[0] = shape.size[1] = shape.size[2] = size;
    shape.grid.assign(static_cast<std::size_t>(size) * size * size, -1);
    for (std::int32_t x = 0; x < size; ++x) {
        for (std::int32_t y = 0; y < size; ++y) {
            for (std::int32_t z = 0; z < size; ++z) {
                bool const edge = x == 0 || y == 0 || z == 0 || x == size - 1 || y == size - 1 || z == size - 1;
                if (edge) {
                    shape.grid[static_cast<std::size_t>(x) * size * size + static_cast<std::size_t>(y) * size + z] =
                        ((x + y + z) % 7) == 0 ? 2 : 1;
                }
            }
        }
    }
    return shape;
}

Shape makeNoise(std::int32_t size, std::int32_t paletteCount) {
    Shape shape;
    shape.name = "noise" + std::to_string(paletteCount) + "_" + std::to_string(size);
    shape.palette.push_back(item("minecraft:air"));
    for (std::int32_t i = 1; i < paletteCount; ++i) {
        shape.palette.push_back(item("minecraft:noise_" + std::to_string(i)));
    }
    shape.size[0] = shape.size[1] = shape.size[2] = size;
    shape.grid.assign(static_cast<std::size_t>(size) * size * size, -1);
    for (std::int32_t y = 0; y < size; ++y) {
        for (std::int32_t z = 0; z < size; ++z) {
            for (std::int32_t x = 0; x < size; ++x) {
                auto const hx = static_cast<std::uint32_t>(x) * 73856093u;
                auto const hy = static_cast<std::uint32_t>(y) * 19349663u;
                auto const hz = static_cast<std::uint32_t>(z) * 83492791u;
                auto const value = static_cast<std::int32_t>((hx ^ hy ^ hz)
                                                            % static_cast<std::uint32_t>(paletteCount));
                if (value != 0) {
                    shape.grid[static_cast<std::size_t>(x) * size * size + static_cast<std::size_t>(y) * size + z] =
                        value;
                }
            }
        }
    }
    return shape;
}

std::size_t litematicEstimate(Shape const& shape) {
    sch::JavaRegion region;
    region.sizeX = shape.size[0];
    region.sizeY = shape.size[1];
    region.sizeZ = shape.size[2];
    for (auto const& entry : shape.palette) {
        sch::JavaPaletteSlot slot;
        slot.name = entry.name;
        region.palette.push_back(std::move(slot));
    }
    region.grid = shape.grid;
    region.totalBlocks = 0;
    for (auto const value : region.grid) {
        if (value >= 0) ++region.totalBlocks;
    }
    sch::LitematicWriteOptions options;
    options.name = shape.name;
    auto const build = sch::buildLitematic(region, options);
    return build.ok() ? build.bytes.size() : 0;
}

bool runShape(Shape const& shape, std::filesystem::path const& dir, double& ratio) {
    sgpk::StructureInput structure;
    structure.name   = shape.name;
    structure.size[0] = shape.size[0];
    structure.size[1] = shape.size[1];
    structure.size[2] = shape.size[2];
    structure.palette = shape.palette;
    structure.grid    = shape.grid;

    std::vector<sgpk::StructureInput> structures{structure};
    auto const file = dir / (shape.name + ".sgpk");
    std::size_t bytes = 0;
    auto const error = sgpk::writeSgpk(file, structures, {}, &bytes);
    if (!error.ok()) {
        std::printf("%-20s FAIL %s\n", shape.name.c_str(), error.message.c_str());
        return false;
    }
    sgpk::Reader reader;
    if (!reader.open(file).ok()) {
        std::printf("%-20s FAIL reopen\n", shape.name.c_str());
        return false;
    }
    std::vector<std::int32_t> decoded;
    if (!reader.decode(0, decoded).ok() || decoded != structure.grid) {
        std::size_t first = 0;
        while (first < decoded.size() && first < structure.grid.size()
               && decoded[first] == structure.grid[first]) {
            ++first;
        }
        std::printf("%-20s FAIL roundtrip at %zu: decoded=%d expected=%d\n", shape.name.c_str(), first,
                    first < decoded.size() ? decoded[first] : -999,
                    first < structure.grid.size() ? structure.grid[first] : -999);
        return false;
    }
    auto const baseline = litematicEstimate(shape);
    ratio = static_cast<double>(baseline) / static_cast<double>(bytes);
    std::printf("%-20s cells=%10llu filled=%9zu  litematic~%9zu  sgpk=%9zu  ratio=%5.2fx  roundtrip=OK\n",
                shape.name.c_str(), static_cast<unsigned long long>(structure.volume()), shape.grid.size() > 0
                    ? static_cast<std::size_t>(std::count_if(shape.grid.begin(), shape.grid.end(),
                                                             [](std::int32_t v) { return v >= 0; }))
                    : 0,
                baseline, bytes, ratio);
    return true;
}

} // namespace

int main() {
    auto const dir = std::filesystem::temp_directory_path() / "sgpk_bench";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    std::vector<Shape> shapes;
    shapes.push_back(makeSolid("plane_1024x1x1", 1024, 1, 1));
    shapes.push_back(makeSolid("line_4096x1x1", 4096, 1, 1));
    shapes.push_back(makeSolid("floor_256x1x256", 256, 1, 256));
    shapes.push_back(makeSolid("wall_1024x64x1", 1024, 64, 1));
    shapes.push_back(makeShell(64));
    shapes.push_back(makeNoise(64, 256));

    double worst = 1e9;
    std::string worstName;
    bool ok = true;
    for (auto const& shape : shapes) {
        double ratio = 0.0;
        ok = runShape(shape, dir, ratio) && ok;
        if (ratio < worst) {
            worst = ratio;
            worstName = shape.name;
        }
    }
    std::printf("\nworst: %s %.2fx\n", worstName.c_str(), worst);
    std::printf(ok ? "[ok] bench shapes passed\n" : "[FAIL] bench shapes failed\n");
    return ok ? 0 : 1;
}
