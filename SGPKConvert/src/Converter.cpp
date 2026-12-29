#include "Converter.h"

#include <fmt/core.h>

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sgpkconvert {
namespace {
namespace structgen = rupina::structures;
constexpr std::string_view kFallback = "minecraft:stone";

struct ParsedTarget {
    std::string name;
    std::vector<structgen::BlockState> states;
};

struct PaletteMapping {
    std::vector<sgpk::PaletteItem> palette;
    std::vector<std::uint32_t> targetIndex;
    std::vector<std::int32_t> liquidIndex;
};

struct PaletteContext {
    PaletteMapping& mapping;
    std::map<std::string, std::uint32_t>& index;
    Counters& counters;
    Policy policy;
    std::string& error;
    std::uint32_t stoneIndex = UINT32_MAX;
};

std::string paletteKey(std::string const& name, std::span<sgpk::StateEntry const> states) {
    std::vector<structgen::BlockState> pairs;
    pairs.reserve(states.size());
    for (auto const& state : states) pairs.push_back({state.key, state.value});
    return structgen::renderStateString(name, pairs);
}

sgpk::PaletteItem toSgpkPalette(std::string const& name,
                                std::span<structgen::BlockState const> states) {
    sgpk::PaletteItem item;
    item.name = name;
    item.states.reserve(states.size());
    for (auto const& state : states) item.states.push_back(sgpk::StateEntry{state.key, state.value, 8});
    return item;
}

std::uint32_t ensurePaletteItem(std::vector<sgpk::PaletteItem>& palette,
                                std::map<std::string, std::uint32_t>& index,
                                sgpk::PaletteItem item) {
    auto const key = paletteKey(item.name, item.states);
    auto const found = index.find(key);
    if (found != index.end()) return found->second;
    auto const id = static_cast<std::uint32_t>(palette.size());
    index.emplace(key, id);
    palette.push_back(std::move(item));
    return id;
}

bool parseTarget(std::string_view rendered, ParsedTarget& target, std::string& error) {
    if (!structgen::parseStateString(rendered, target.name, target.states)) {
        error = "映射目标状态非法：" + std::string(rendered);
        return false;
    }
    return true;
}

bool addTarget(PaletteContext& context, std::string_view rendered, std::uint32_t& result) {
    ParsedTarget target;
    if (!parseTarget(rendered, target, context.error)) return false;
    result = ensurePaletteItem(context.mapping.palette, context.index,
                               toSgpkPalette(target.name, target.states));
    return true;
}

bool addLiquid(PaletteContext& context, std::string_view rendered, std::uint32_t& result) {
    ParsedTarget target;
    if (!parseTarget(rendered, target, context.error)) return false;
    sgpk::PaletteItem liquid;
    liquid.name = target.name;
    for (auto const& state : target.states) {
        auto const type = state.key == "liquid_depth" ? std::uint8_t{3} : std::uint8_t{8};
        liquid.states.push_back(sgpk::StateEntry{state.key, state.value, type});
    }
    result = ensurePaletteItem(context.mapping.palette, context.index, std::move(liquid));
    return true;
}

bool mapItem(sgpk::PaletteItem const& item, structgen::ReleaseBlockMap const& map,
             PaletteContext& context, std::uint32_t& target, std::int32_t& liquid) {
    std::vector<structgen::BlockState> states;
    states.reserve(item.states.size());
    for (auto const& state : item.states) states.push_back({state.key, state.value});
    auto const handle = map.resolveBlock(item.name);
    auto const result = handle.translate(states);
    if (!result.extra.empty()) {
        std::uint32_t liquidId = 0;
        if (!addLiquid(context, result.extra, liquidId)) return false;
        liquid = static_cast<std::int32_t>(liquidId);
    }
    if (result.status == structgen::ReleaseStatus::Candidate
        || result.status == structgen::ReleaseStatus::Rail) {
        ++context.counters.mapped;
        return addTarget(context, result.primary, target);
    }
    if (result.status == structgen::ReleaseStatus::Filtered) {
        ++context.counters.filtered;
        target = 0;
        return true;
    }
    if (result.status == structgen::ReleaseStatus::Dropped) {
        ++context.counters.dropped;
        target = 0;
        return true;
    }
    ++context.counters.unknown;
    if (result.status == structgen::ReleaseStatus::ContextRequired) ++context.counters.contextRequired;
    switch (context.policy) {
    case Policy::Fail:
        context.error = fmt::format("未映射方块：{}", item.name);
        return false;
    case Policy::Air:
        target = 0;
        return true;
    case Policy::Stone:
        if (context.stoneIndex == UINT32_MAX)
            context.stoneIndex = ensurePaletteItem(context.mapping.palette, context.index,
                                                   sgpk::PaletteItem{std::string(kFallback), {}});
        target = context.stoneIndex;
        return true;
    case Policy::Keep:
        target = ensurePaletteItem(context.mapping.palette, context.index,
                                   sgpk::PaletteItem{item.name, item.states});
        return true;
    }
    return false;
}

bool mapPalette(sgpk::Reader const& reader, std::size_t structureIndex,
                structgen::ReleaseBlockMap const& map, Policy policy, Counters& counters,
                PaletteMapping& mapping, std::string& error) {
    std::map<std::string, std::uint32_t> index;
    mapping.palette.push_back(sgpk::PaletteItem{"minecraft:air", {}});
    index.emplace("minecraft:air", 0);
    PaletteContext context{mapping, index, counters, policy, error};

    std::size_t paletteCount = 0;
    while (reader.paletteItem(structureIndex, paletteCount) != nullptr) ++paletteCount;
    mapping.targetIndex.reserve(paletteCount);
    mapping.liquidIndex.reserve(paletteCount);
    for (std::size_t p = 0; p < paletteCount; ++p) {
        auto const* item = reader.paletteItem(structureIndex, p);
        std::uint32_t target = 0;
        std::int32_t liquid = -1;
        if (!mapItem(*item, map, context, target, liquid)) {
            error = context.error;
            return false;
        }
        mapping.targetIndex.push_back(target);
        mapping.liquidIndex.push_back(liquid);
    }
    return true;
}
} // namespace

ConversionError convertStructure(sgpk::Reader const& reader, std::size_t index,
                                 structgen::ReleaseBlockMap const& map, Policy policy,
                                 StructureResult& out) {
    ConversionError result;
    auto const info = reader.structure(index);
    out.name = info.name;
    PaletteMapping mapping;
    if (!mapPalette(reader, index, map, policy, out.counters, mapping, result.message)) {
        result.ok = false;
        return result;
    }

    std::vector<std::int32_t> grid;
    auto const decodeError = reader.decode(index, grid);
    if (!decodeError.ok()) {
        result.ok = false;
        result.message = decodeError.message;
        return result;
    }
    std::vector<sgpk::LiquidEntry> liquids;
    for (std::size_t cell = 0; cell < grid.size(); ++cell) {
        auto& value = grid[cell];
        if (value < 0) continue;
        auto const paletteIndex = static_cast<std::size_t>(value);
        if (paletteIndex >= mapping.targetIndex.size()) {
            result.ok = false;
            result.message = "网格引用了越界调色板";
            return result;
        }
        if (mapping.liquidIndex[paletteIndex] >= 0) {
            liquids.push_back(sgpk::LiquidEntry{static_cast<std::uint32_t>(cell),
                                                static_cast<std::uint32_t>(mapping.liquidIndex[paletteIndex])});
        }
        value = static_cast<std::int32_t>(mapping.targetIndex[paletteIndex]);
    }
    out.counters.liquidCells += liquids.size();

    sgpk::StructureInput structure;
    structure.name = info.name;
    for (int axis = 0; axis < 3; ++axis) {
        structure.min[axis]  = info.min[axis];
        structure.size[axis] = info.size[axis];
    }
    structure.palette = std::move(mapping.palette);
    structure.grid    = std::move(grid);
    structure.liquids = std::move(liquids);
    structure.edition = sgpk::Edition::Bedrock;
    out.structure = std::move(structure);
    return result;
}

} // namespace sgpkconvert
