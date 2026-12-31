#include "sgpk/SgpkArchive.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>

namespace {

struct Expected {
    char const*  file;
    std::size_t  structures;
    std::uint64_t cells;
    std::uint64_t filled;
};

Expected const kFixtures[] = {
    {"end-hall-sirius.sgpk", 1, 22106644, 345391},
    {"shuxing-port.sgpk", 1, 37922586, 594433},
    {"grandcypher.sgpk", 59, 5899188, 346181},
    {"frost-crown.sgpk", 1, 2260992, 496927},
    {"autosort-220.sgpk", 1, 56448, 23016},
};

int gChecks = 0;
int gFailures = 0;

void check(bool condition, std::string const& what) {
    ++gChecks;
    if (condition) return;
    ++gFailures;
    std::string line = "[FAIL] " + what + "\n";
    std::fputs(line.c_str(), stdout);
}

void checkFixture(std::filesystem::path const& dir, Expected const& expected) {
    std::string const label = expected.file;
    sgpk::ArchiveReadOptions options;
    options.content = sgpk::Content::Blocks;
    options.integrity = sgpk::Integrity::Full;
    auto opened = sgpk::Archive::open(dir / expected.file, options);
    check(opened.ok(), label + " 打开");
    if (!opened.ok()) return;
    auto archive = std::move(opened).value();
    check(archive.structureCount() == expected.structures, label + " 结构数");
    std::uint64_t volume = 0;
    std::uint64_t filled = 0;
    bool decoded = true;
    for (std::size_t i = 0; i < archive.structureCount(); ++i) {
        auto view = archive.structure(i);
        if (!view) {
            decoded = false;
            break;
        }
        auto const info = view->info();
        volume += static_cast<std::uint64_t>(info.size[0])
                * static_cast<std::uint64_t>(info.size[1])
                * static_cast<std::uint64_t>(info.size[2]);
        filled += info.cells;
        auto blocks = view->blocks();
        if (!blocks) {
            decoded = false;
            break;
        }
        auto grid = blocks->decode();
        if (!grid.ok()) {
            decoded = false;
            break;
        }
    }
    check(decoded, label + " 全结构解码");
    check(volume == expected.cells, label + " 体积");
    check(filled == expected.filled, label + " 非空气格数");
}

} // namespace

int main() {
    std::filesystem::path const dir = SGPK_REAL_FIXTURE_DIR;
    for (auto const& fixture : kFixtures) checkFixture(dir, fixture);
    std::string summary = std::to_string(gChecks) + " 项检查，失败 "
                        + std::to_string(gFailures) + " 项\n";
    std::fputs(summary.c_str(), stdout);
    if (gFailures == 0) {
        std::fputs("[ok] SGPK 真实样本夹具回归全部通过\n", stdout);
        return 0;
    }
    return 1;
}
