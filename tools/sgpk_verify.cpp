// 校验任意 .sgpk：打印每个结构的名字/尺寸/调色板/非默认格数与网格哈希。
// 跨语言写入测试用：不同语言写出的文件应输出完全相同的行。
//
//   sgpk_verify <file.sgpk> [expected_prefix]

#include "sgpk/SgpkFormat.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace sgpk = litematicabe::core::sgpk;

namespace {

std::uint64_t fnvGrid(std::vector<std::int32_t> const& grid) {
    std::uint64_t hash = 1469598103934665603ull;
    for (auto const cell : grid) {
        auto const value = static_cast<std::uint32_t>(cell);
        for (int shift = 0; shift < 32; shift += 8) {
            hash ^= (value >> shift) & 0xFFu;
            hash *= 1099511628211ull;
        }
    }
    return hash;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: sgpk_verify <file.sgpk>\n");
        return 2;
    }
    sgpk::Reader reader;
    auto const  openError = reader.open(std::filesystem::path(argv[1]));
    if (!openError.ok()) {
        std::fprintf(stderr, "open: %s\n", openError.message.c_str());
        return 1;
    }
    for (std::size_t i = 0; i < reader.structureCount(); ++i) {
        auto const info = reader.structure(i);
        std::vector<std::int32_t> grid;
        auto const decodeError = reader.decode(i, grid);
        if (!decodeError.ok()) {
            std::fprintf(stderr, "decode %zu: %s\n", i, decodeError.message.c_str());
            return 1;
        }
        std::size_t paletteCount = 0;
        while (reader.paletteItem(i, paletteCount) != nullptr) ++paletteCount;
        std::printf("%s|%dx%dx%d|cells=%llu|palette=%zu|liquids=%zu|entities=%zu|fnv=0x%016llx\n",
                    info.name.c_str(), info.size[0], info.size[1], info.size[2],
                    static_cast<unsigned long long>(info.cells), paletteCount,
                    reader.liquidCount(i), reader.blockEntityCount(i),
                    static_cast<unsigned long long>(fnvGrid(grid)));
    }
    return 0;
}
