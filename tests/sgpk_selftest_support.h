#pragma once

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

namespace {
using namespace sgpk;

int gChecks = 0;
int gFailures = 0;

void check(bool condition, std::string const& what) {
    ++gChecks;
    if (condition) return;
    ++gFailures;
    std::string line = "[FAIL] " + what + "\n";
    std::fputs(line.c_str(), stdout);
}

std::vector<PaletteView> makePalette() {
    static std::vector<StateView> s0, s1, s2;
    static bool const initialized = [] {
        s0 = {};
        s1 = {};
        s2 = {{{"weirdo_direction", "2", 3}, {"upside_down_bit", "1", 1}}};
        return true;
    }();
    (void)initialized;
    return {{"minecraft:air", s0}, {"minecraft:stone", s1},
            {"minecraft:oak_stairs", s2}, {"minecraft:test_string", {}}};
}

PaletteItem legacyItem(std::string name, std::vector<StateEntry> states = {}) {
    PaletteItem item;
    item.name = std::move(name);
    item.states = std::move(states);
    return item;
}

StructureInput makeLegacy(std::string name, std::int32_t ox, std::int32_t oy, std::int32_t oz) {
    StructureInput out;
    out.name = std::move(name);
    out.min[0] = ox;
    out.min[1] = oy;
    out.min[2] = oz;
    out.size[0] = 9;
    out.size[1] = 5;
    out.size[2] = 7;
    out.palette = {legacyItem("minecraft:air"), legacyItem("minecraft:stone"),
                   legacyItem("minecraft:oak_stairs",
                              {{"weirdo_direction", "2", 3}, {"upside_down_bit", "1", 1}}),
                   legacyItem("minecraft:test_string", {{"variant", "demo", 8}})};
    out.grid.assign(static_cast<std::size_t>(out.volume()), -1);
    for (std::int32_t x = 0; x < out.size[0]; ++x) {
        for (std::int32_t y = 0; y < out.size[1]; ++y) {
            for (std::int32_t z = 0; z < out.size[2]; ++z) {
                auto const value = (x * 7 + y * 3 + z * 11) % 4;
                if (value != 0) {
                    out.grid[static_cast<std::size_t>(x) * out.size[1] * out.size[2]
                             + static_cast<std::size_t>(y) * out.size[2] + z] = value;
                }
            }
        }
    }
    return out;
}

std::vector<StructureInput> makeStructures() {
    auto a = makeLegacy("alpha", 0, 0, 0);
    auto b = makeLegacy("beta", 100, -20, 7);
    a.liquids = {{5, 1}, {17, 2}};
    a.blockEntities = {{9, {0x0A, 0x00, 0x00, 0x00}}};
    a.edition = Edition::Java;
    a.editionVersion = 1234;
    a.sourcePack = "test:pack";
    Container c;
    c.cell = 3;
    ItemData item;
    item.slot = 2;
    item.id = "minecraft:stone";
    item.count = 3;
    item.damage = 0xFFFF;
    item.data = {1, 2, 3};
    c.items.push_back(std::move(item));
    a.containers.push_back(std::move(c));
    return {std::move(a), std::move(b)};
}

struct NewInput {
    std::vector<std::vector<StateView>> states;
    std::vector<PaletteView> palette;
    std::vector<LiquidEntry> liquids;
    std::vector<BlockEntityView> entities;
    std::vector<std::vector<ItemView>> itemArrays;
    std::vector<ContainerView> containers;
    StructureDescView desc;
    std::span<std::int32_t const> grid;
};

NewInput viewOf(StructureInput const& src) {
    NewInput out;
    out.states.resize(src.palette.size());
    for (std::size_t p = 0; p < src.palette.size(); ++p) {
        for (auto const& state : src.palette[p].states) {
            out.states[p].push_back(StateView{state.key, state.value, state.type});
        }
    }
    out.palette.reserve(src.palette.size());
    for (std::size_t p = 0; p < src.palette.size(); ++p) {
        out.palette.push_back(PaletteView{src.palette[p].name, out.states[p]});
    }
    out.liquids = src.liquids;
    for (auto const& entity : src.blockEntities) {
        out.entities.push_back(BlockEntityView{entity.cell, entity.nbt});
    }
    out.itemArrays.resize(src.containers.size());
    for (std::size_t c = 0; c < src.containers.size(); ++c) {
        for (auto const& item : src.containers[c].items) {
            out.itemArrays[c].push_back(
                ItemView{item.slot, item.id, item.count, item.damage, item.data});
        }
        out.containers.push_back(ContainerView{src.containers[c].cell, out.itemArrays[c]});
    }
    out.desc.name = src.name;
    for (int axis = 0; axis < 3; ++axis) {
        out.desc.min[axis] = src.min[axis];
        out.desc.size[axis] = src.size[axis];
    }
    out.desc.palette = out.palette;
    out.desc.edition = src.edition;
    out.desc.editionVersion = src.editionVersion;
    out.desc.sourcePack = src.sourcePack;
    out.grid = src.grid;
    return out;
}

std::vector<std::uint8_t> readFile(std::filesystem::path const& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

bool writeNew(std::filesystem::path const& path, std::vector<StructureInput> const& structures,
              Encoding encoding, Compression compression) {
    ArchiveWriteOptions options;
    options.compression = compression;
    auto writer = ArchiveWriter::create(path, options);
    if (!writer.ok()) return false;
    for (auto const& structure : structures) {
        auto input = viewOf(structure);
        StructureInputView view{input.desc, input.grid, input.liquids, input.entities,
                                input.containers};
        auto result = writer.value().writeStructure(view, encoding);
        if (!result.ok()) {
            std::string line = "write: " + result.error().message + "\n";
            std::fputs(line.c_str(), stdout);
            return false;
        }
    }
    auto result = writer.value().finish();
    if (!result.ok()) {
        std::string line = "finish: " + result.error().message + "\n";
        std::fputs(line.c_str(), stdout);
        return false;
    }
    return true;
}

bool checkArchive(std::filesystem::path const& path, std::vector<StructureInput> const& sources) {
    ArchiveReadOptions options;
    options.content = Content::All;
    options.integrity = Integrity::Full;
    auto opened = Archive::open(path, options);
    if (!opened.ok()) return false;
    auto archive = std::move(opened).value();
    if (archive.structureCount() != sources.size()) return false;
    for (std::size_t index = 0; index < sources.size(); ++index) {
        auto view = archive.structure(index);
        if (!view) return false;
        auto const info = view->info();
        auto const& src = sources[index];
        if (info.name != src.name || info.size[0] != src.size[0]
            || info.size[1] != src.size[1] || info.size[2] != src.size[2]) return false;
        auto blocks = view->blocks();
        if (!blocks) return false;
        if (blocks->palette().size() != src.palette.size()) return false;
        auto decoded = blocks->decode();
        if (!decoded.ok() || decoded.value().cells().size() != src.grid.size()) return false;
        if (!std::equal(src.grid.begin(), src.grid.end(), decoded.value().cells().begin())) return false;
        if (blocks->liquids().size() != src.liquids.size()) return false;
        auto entities = view->blockEntities();
        if (!entities || entities->size() != src.blockEntities.size()) return false;
        auto containers = view->containers();
        if (!containers || containers->size() != src.containers.size()) return false;
    }
    return true;
}
} // namespace
