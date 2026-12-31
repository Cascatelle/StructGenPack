#include "sgpk/SgpkArchive.h"
#include "sgpk/SgpkWriter.h"
#include "sgpk/SgpkFormat.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace sgpk {
FormatError writeSgpkLegacy(std::filesystem::path const&, std::span<StructureInput const>,
                            WriteOptions const&, std::size_t*);
}

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace {

using namespace sgpk;

std::int32_t hash32(std::int32_t a, std::int32_t b, std::int32_t c) {
    std::uint32_t h = 2166136261u;
    for (auto const value : {a, b, c}) {
        h = (h ^ static_cast<std::uint32_t>(value)) * 16777619u;
    }
    return static_cast<std::int32_t>(h & 0x7FFFFFFF);
}

StructureInput makeTerrain() {
    StructureInput out;
    out.name = "bench-terrain";
    out.size[0] = 320;
    out.size[1] = 96;
    out.size[2] = 288;
    out.palette = {PaletteItem{"minecraft:air", {}}, PaletteItem{"minecraft:stone", {}},
                   PaletteItem{"minecraft:dirt", {}}, PaletteItem{"minecraft:grass_block", {}},
                   PaletteItem{"minecraft:water", {}}};
    out.grid.assign(static_cast<std::size_t>(out.volume()), -1);
    for (std::int32_t z = 0; z < out.size[2]; ++z) {
        for (std::int32_t x = 0; x < out.size[0]; ++x) {
            auto const height = 8 + hash32(x, z, 7) % 32;
            for (std::int32_t y = 0; y < height; ++y) {
                auto value = 1;
                if (y >= height - 4) value = 2;
                if (y == height - 1) value = 3;
                out.grid[static_cast<std::size_t>(x) * 96 * 288 + static_cast<std::size_t>(y) * 288 + z] = value;
            }
            out.grid[static_cast<std::size_t>(x) * 96 * 288
                     + static_cast<std::size_t>(height) * 288 + z] = 4;
        }
    }
    return out;
}

StructureInput makeNoise() {
    StructureInput out;
    out.name = "bench-noise";
    out.size[0] = 320;
    out.size[1] = 96;
    out.size[2] = 288;
    out.palette.push_back(PaletteItem{"minecraft:air", {}});
    for (int i = 1; i < 32; ++i) {
        out.palette.push_back(PaletteItem{"minecraft:noise_" + std::to_string(i), {}});
    }
    out.grid.assign(static_cast<std::size_t>(out.volume()), -1);
    for (std::int32_t x = 0; x < out.size[0]; ++x) {
        for (std::int32_t y = 0; y < out.size[1]; ++y) {
            for (std::int32_t z = 0; z < out.size[2]; ++z) {
                out.grid[static_cast<std::size_t>(x) * 96 * 288 + static_cast<std::size_t>(y) * 288 + z]
                    = 1 + hash32(x, y, z) % 31;
            }
        }
    }
    return out;
}

std::vector<PaletteView> paletteViews(StructureInput const& structure) {
    static std::vector<std::vector<StateView>> states;
    states.clear();
    states.resize(structure.palette.size());
    std::vector<PaletteView> views;
    views.reserve(structure.palette.size());
    for (std::size_t p = 0; p < structure.palette.size(); ++p) {
        for (auto const& state : structure.palette[p].states) {
            states[p].push_back(StateView{state.key, state.value, state.type});
        }
    }
    for (std::size_t p = 0; p < structure.palette.size(); ++p) {
        views.push_back(PaletteView{structure.palette[p].name, states[p]});
    }
    return views;
}

double milliseconds(std::chrono::steady_clock::time_point from,
                    std::chrono::steady_clock::time_point to) {
    return std::chrono::duration<double, std::milli>(to - from).count();
}

double peakMegabytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
        return static_cast<double>(counters.PeakWorkingSetSize) / (1024.0 * 1024.0);
    }
#endif
    return 0.0;
}

void report(std::string const& mode, std::size_t bytes, double elapsed, std::uint64_t volume) {
    std::string line = mode + " bytes=" + std::to_string(bytes)
                     + " cells=" + std::to_string(volume)
                     + " ms=" + std::to_string(elapsed)
                     + " peak_mb=" + std::to_string(peakMegabytes()) + "\n";
    std::fputs(line.c_str(), stdout);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fputs("usage: sgpk_bench <write-old|write-stream|open-old|open-new|decode-old|decode-new|visit-new> <file> [iterations]\n", stdout);
        return 1;
    }
    std::string const mode = argv[1];
    std::filesystem::path const file = argv[2];
    int const iterations = argc > 3 ? std::stoi(argv[3]) : 3;
    auto structure = makeTerrain();
    auto const volume = structure.volume();
    if (mode == "write-old") {
            WriteOptions options;
            options.packTarget = 64 * 1024;
            std::size_t bytes = 0;
            auto const start = std::chrono::steady_clock::now();
            for (int i = 0; i < iterations; ++i) {
                std::vector<StructureInput> structures{structure};
                auto const error = writeSgpkLegacy(file, structures, options, &bytes);
                if (!error.ok()) return 2;
            }
            auto const end = std::chrono::steady_clock::now();
            report(mode, bytes, milliseconds(start, end) / iterations, volume);
            return 0;
    }
    if (mode == "write-stream") {
            ArchiveWriteOptions options;
            options.compression = Compression::Size;
            options.packTarget = 64 * 1024;
            auto const start = std::chrono::steady_clock::now();
            for (int i = 0; i < iterations; ++i) {
                auto writer = ArchiveWriter::create(file, options);
                if (!writer.ok()) return 2;
                auto views = paletteViews(structure);
                StructureDescView desc;
                desc.name = structure.name;
                for (int axis = 0; axis < 3; ++axis) {
                    desc.min[axis] = structure.min[axis];
                    desc.size[axis] = structure.size[axis];
                }
                desc.palette = views;
                StructureInputView input{desc, structure.grid, structure.liquids, {}, {}};
                if (!writer.value().writeStructure(input, Encoding::Stream).ok()) return 2;
                if (!writer.value().finish().ok()) return 2;
            }
            auto const end = std::chrono::steady_clock::now();
            report(mode, std::filesystem::file_size(file), milliseconds(start, end) / iterations, volume);
            return 0;
    }
    if (mode == "write-noise") {
        auto noise = makeNoise();
        ArchiveWriteOptions options;
        options.compression = Compression::Size;
        options.packTarget = 64 * 1024;
        auto const start = std::chrono::steady_clock::now();
        auto writer = ArchiveWriter::create(file, options);
        if (!writer.ok()) return 2;
        auto views = paletteViews(noise);
        StructureDescView desc;
        desc.name = noise.name;
        for (int axis = 0; axis < 3; ++axis) {
            desc.min[axis] = noise.min[axis];
            desc.size[axis] = noise.size[axis];
        }
        desc.palette = views;
        StructureInputView input{desc, noise.grid, noise.liquids, {}, {}};
        if (!writer.value().writeStructure(input, Encoding::Stream).ok()) return 2;
        if (!writer.value().finish().ok()) return 2;
        auto const end = std::chrono::steady_clock::now();
        report(mode, std::filesystem::file_size(file), milliseconds(start, end), noise.volume());
        return 0;
    }
    if (mode == "open-old" || mode == "decode-old") {
            auto const start = std::chrono::steady_clock::now();
            std::uint64_t cells = 0;
            for (int i = 0; i < iterations; ++i) {
                Reader reader;
                if (!reader.open(file).ok()) return 2;
                if (mode == "decode-old") {
                    std::vector<std::int32_t> grid;
                    if (!reader.decode(0, grid).ok()) return 2;
                    cells += grid.size();
                }
            }
            auto const end = std::chrono::steady_clock::now();
            report(mode, std::filesystem::file_size(file), milliseconds(start, end) / iterations,
                   mode == "decode-old" ? cells : volume);
            return 0;
    }
    if (mode == "open-new" || mode == "decode-new" || mode == "visit-new") {
            ArchiveReadOptions options;
            options.content = Content::Blocks;
            auto const start = std::chrono::steady_clock::now();
            std::uint64_t cells = 0;
            for (int i = 0; i < iterations; ++i) {
                auto opened = Archive::open(file, options);
                if (!opened.ok()) return 2;
                auto blocks = opened.value().structure(0)->blocks();
                if (!blocks) return 2;
                if (mode == "decode-new") {
                    auto decoded = blocks->decode();
                    if (!decoded.ok()) return 2;
                    cells += decoded.value().cells().size();
                } else if (mode == "visit-new") {
                    std::uint64_t visited = 0;
                    auto error = blocks->visitChunks([&](ChunkView const& chunk) {
                        visited += chunk.cells.size();
                        return true;
                    });
                    if (!error.ok()) return 2;
                    cells += visited;
                }
            }
            auto const end = std::chrono::steady_clock::now();
            report(mode, std::filesystem::file_size(file), milliseconds(start, end) / iterations,
                   mode == "open-new" ? volume : cells);
            return 0;
    }
    return 1;
}
