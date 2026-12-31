#include "sgpk/SgpkArchive.h"
#include "sgpk/SgpkWriter.h"
#include "sgpk/SgpkFormat.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "sgpk_selftest_support.h"

namespace sgpk {
FormatError writeSgpkLegacy(std::filesystem::path const&, std::span<StructureInput const>,
                            WriteOptions const&, std::size_t*);
}

namespace {

using namespace sgpk;

void testByteIdentical(std::filesystem::path const& dir) {
    auto const structures = makeStructures();
    auto const legacy = dir / "legacy.sgpk";
    auto const current = dir / "new-smallest.sgpk";
    std::size_t bytes = 0;
    auto error = writeSgpkLegacy(legacy, structures, {}, &bytes);
    check(error.ok(), "旧写端写文件");
    check(writeNew(current, structures, Encoding::Smallest, Compression::Size), "新写端 Smallest/Size 写文件");
    auto const a = readFile(legacy);
    auto const b = readFile(current);
    check(!a.empty() && a == b, "新旧写端 Size+Smallest 逐字节一致");
    if (a != b) {
        std::size_t i = 0;
        while (i < a.size() && i < b.size() && a[i] == b[i]) ++i;
        std::string line = "首个差异偏移 " + std::to_string(i) + "\n";
        std::fputs(line.c_str(), stdout);
    }
    check(checkArchive(current, structures), "新读端完整读回新文件");
}

void testReaders(std::filesystem::path const& dir) {
    auto const structures = makeStructures();
    auto const path = dir / "legacy.sgpk";
    ArchiveReadOptions metadata;
    metadata.content = Content::Metadata;
    auto opened = Archive::open(path, metadata);
    check(opened.ok() && opened.value().structureCount() == structures.size(), "Metadata 打开");
    if (opened.ok()) {
        auto view = opened.value().structure(0);
        check(view && !view->blocks() && !view->blockEntities() && !view->containers(),
              "Metadata 不暴露未请求内容");
        check(view && view->edition() == Edition::Java && view->editionVersion() == 1234,
              "Metadata 可读版本方言");
        check(!opened.value().structure(99).has_value(), "越界结构返回 nullopt");
    }
    ArchiveReadOptions blocks;
    blocks.content = Content::Blocks | Content::BlockEntities;
    auto some = Archive::open(path, blocks);
    check(some.ok(), "按位打开 Blocks+BlockEntities");
    if (some.ok()) {
        auto view = some.value().structure(0);
        check(view && view->blocks() && view->blockEntities() && !view->containers(),
              "只暴露已请求内容");
    }
    auto bytes = readFile(path);
    auto borrowed = Archive::openBorrowed(bytes, {});
    check(borrowed.ok(), "借用内存打开");
    auto owned = Archive::openOwned(std::move(bytes), {});
    check(owned.ok(), "接管内存打开");
    if (owned.ok()) {
        auto blocksView = owned.value().structure(0)->blocks();
        check(blocksView && blocksView->decode().ok(), "内存归档可解码");
    }
}

void testStreamAndFlat(std::filesystem::path const& dir) {
    auto const structures = makeStructures();
    auto streamFile = dir / "new-stream.sgpk";
    check(writeNew(streamFile, structures, Encoding::Stream, Compression::Balanced), "Stream 写入");
    check(checkArchive(streamFile, structures), "Stream 完整读回");
    auto flatFile = dir / "new-flat.sgpk";
    check(writeNew(flatFile, structures, Encoding::Flat, Compression::Balanced), "Flat 写入");
    check(checkArchive(flatFile, structures), "Flat 完整读回");
    auto opened = Archive::open(flatFile);
    check(opened.ok(), "打开 Flat 文件");
    if (!opened.ok()) return;
    auto blocks = opened.value().structure(0)->blocks();
    bool matched = true;
    auto error = blocks->visitChunks([&](ChunkView const& chunk) {
        auto const& src = structures[0];
        for (int y = 0; y < chunk.size[1] && matched; ++y) {
            for (int z = 0; z < chunk.size[2] && matched; ++z) {
                for (int x = 0; x < chunk.size[0]; ++x) {
                    auto const wx = chunk.origin[0] + x;
                    auto const wy = chunk.origin[1] + y;
                    auto const wz = chunk.origin[2] + z;
                    auto const expected = src.grid[static_cast<std::size_t>(wx) * src.size[1] * src.size[2]
                                                   + static_cast<std::size_t>(wy) * src.size[2] + wz];
                    auto const actual = chunk.cells[static_cast<std::size_t>(y) * chunk.size[2] * chunk.size[0]
                                                    + static_cast<std::size_t>(z) * chunk.size[0] + x];
                    if (actual != (expected < 0 ? 0u : static_cast<std::uint32_t>(expected))) {
                        matched = false;
                        break;
                    }
                }
            }
        }
        return matched;
    });
    check(error.ok() && matched, "Flat visitChunks 与源网格一致");
}

std::int32_t terrainHash(std::int32_t a, std::int32_t b, std::int32_t c) {
    std::uint32_t h = 2166136261u;
    for (auto const value : {a, b, c}) {
        h = (h ^ static_cast<std::uint32_t>(value)) * 16777619u;
    }
    return static_cast<std::int32_t>(h & 0x7FFFFFFF);
}

void testLargeRoundTrip(std::filesystem::path const& dir) {
    StructureInput structure;
    structure.name = "large";
    structure.size[0] = 320;
    structure.size[1] = 96;
    structure.size[2] = 288;
    structure.palette = {PaletteItem{"minecraft:air", {}}, PaletteItem{"minecraft:stone", {}},
                         PaletteItem{"minecraft:dirt", {}}, PaletteItem{"minecraft:grass_block", {}},
                         PaletteItem{"minecraft:water", {}}};
    structure.grid.assign(static_cast<std::size_t>(structure.volume()), -1);
    for (std::int32_t z = 0; z < structure.size[2]; ++z) {
        for (std::int32_t x = 0; x < structure.size[0]; ++x) {
            auto const height = 8 + terrainHash(x, z, 7) % 32;
            for (std::int32_t y = 0; y < height; ++y) {
                auto value = 1;
                if (y >= height - 4) value = 2;
                if (y == height - 1) value = 3;
                structure.grid[static_cast<std::size_t>(x) * 96 * 288
                               + static_cast<std::size_t>(y) * 288 + z] = value;
            }
            structure.grid[static_cast<std::size_t>(x) * 96 * 288
                           + static_cast<std::size_t>(height) * 288 + z] = 4;
        }
    }
    check(structure.volume() > 8000000ull, "大结构超过 800 万格");
    auto const file = dir / "large.sgpk";
    check(writeNew(file, {structure}, Encoding::Stream, Compression::Balanced), "大结构 Stream 写入");
    check(checkArchive(file, {structure}), "大结构完整读回");
}

void testChunkSink(std::filesystem::path const& dir) {
    ArchiveReadOptions options;
    options.content = Content::All;
    auto source = Archive::open(dir / "legacy.sgpk", options);
    check(source.ok(), "打开转换源");
    if (!source.ok()) return;
    auto const view = source.value().structure(0);
    auto const blocks = view->blocks();
    auto const info = view->info();
    auto out = dir / "chunk-sink.sgpk";
    auto writer = ArchiveWriter::create(out);
    check(writer.ok(), "创建区块写入器归档");
    if (!writer.ok()) return;
    StructureDescView desc;
    desc.name = info.name;
    for (int axis = 0; axis < 3; ++axis) {
        desc.min[axis] = info.min[axis];
        desc.size[axis] = info.size[axis];
    }
    desc.palette = blocks->palette();
    desc.edition = view->edition();
    desc.editionVersion = view->editionVersion();
    desc.sourcePack = view->sourcePack();
    auto sink = writer.value().beginChunkedStructure(desc);
    check(sink.ok(), "开始区块写入器");
    if (!sink.ok()) return;
    bool chunksOk = true;
    auto visited = blocks->visitChunks([&](ChunkView const& chunk) {
        auto result = sink.value().writeChunk(chunk);
        if (!result.ok()) {
            chunksOk = false;
            return false;
        }
        return true;
    });
    check(visited.ok() && chunksOk, "逐区块写入");
    auto entities = view->blockEntities();
    auto containers = view->containers();
    check(sink.value().writeLiquids(blocks->liquids()).ok(), "写入液体");
    check(sink.value().writeBlockEntities(*entities).ok(), "写入方块实体");
    check(sink.value().writeContainers(*containers).ok(), "写入容器");
    check(sink.value().commit().ok(), "提交区块结构");
    check(writer.value().finish().ok(), "完成区块写入器归档");
    auto legacy = makeStructures();
    legacy.resize(1);
    check(checkArchive(out, legacy), "区块写入器结果可读回");
}

void testCorruptionAndAtomic(std::filesystem::path const& dir) {
    auto const good = dir / "legacy.sgpk";
    auto data = readFile(good);
    check(data.size() > 16, "基线文件可读");
    if (data.size() <= 16) return;
    data.back() ^= 0x5A;
    auto corrupt = dir / "corrupt-pack.sgpk";
    {
        std::ofstream out(corrupt, std::ios::binary);
        out.write(reinterpret_cast<char const*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    ArchiveReadOptions onAccess;
    onAccess.content = Content::Blocks;
    auto opened = Archive::open(corrupt, onAccess);
    check(opened.ok(), "OnAccess 打开不触碰 pack");
    if (opened.ok()) {
        auto decoded = opened.value().structure(0)->blocks()->decode();
        check(!decoded.ok() && decoded.error().code == ErrorCode::Corrupt, "OnAccess 访问损坏 pack 报 Corrupt");
        check(!opened.value().verify().ok(), "verify 发现损坏段");
    }
    ArchiveReadOptions full;
    full.content = Content::Blocks;
    full.integrity = Integrity::Full;
    check(!Archive::open(corrupt, full).ok(), "Full 打开时发现损坏");

    auto target = dir / "atomic.sgpk";
    auto copied = readFile(good);
    {
        std::ofstream out(target, std::ios::binary);
        out.write(reinterpret_cast<char const*>(copied.data()), static_cast<std::streamsize>(copied.size()));
    }
    {
        auto writer = ArchiveWriter::create(target);
        check(writer.ok(), "创建原子替换测试写入器");
        if (writer.ok()) {
            auto palette = makePalette();
            StructureDescView desc;
            desc.name = "abandoned";
            desc.size[0] = 1;
            desc.size[1] = 1;
            desc.size[2] = 1;
            desc.palette = palette;
            {
                auto sink = writer.value().beginChunkedStructure(desc);
                check(sink.ok(), "开始后放弃的区块写入器");
            }
            check(!writer.value().finish().ok(), "未提交写入器 finish 失败");
        }
    }
    check(readFile(target) == copied, "失败 finish 不破坏旧目标文件");
}

} // namespace

int main() {
    auto const dir = std::filesystem::temp_directory_path() / "sgpk_selftest";
    std::error_code error;
    std::filesystem::remove_all(dir, error);
    std::filesystem::create_directories(dir, error);

    testByteIdentical(dir);
    testReaders(dir);
    testStreamAndFlat(dir);
    testLargeRoundTrip(dir);
    testChunkSink(dir);
    testCorruptionAndAtomic(dir);

    std::string summary = std::to_string(gChecks) + " 项检查，失败 " + std::to_string(gFailures) + " 项\n";
    std::fputs(summary.c_str(), stdout);
    if (gFailures == 0) {
        std::fputs("[ok] SGPK 新接口回归全部通过\n", stdout);
        return 0;
    }
    return 1;
}
