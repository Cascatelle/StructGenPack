#pragma once

#include "sgpk/SgpkFormat.h"
#include "structures/ReleaseBlockMap.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace sgpkconvert {

enum class Policy { Fail, Stone, Air, Keep };

struct Counters {
    std::uint64_t mapped{};
    std::uint64_t filtered{};
    std::uint64_t dropped{};
    std::uint64_t unknown{};
    std::uint64_t contextRequired{};
    std::uint64_t liquidCells{};
};

struct StructureResult {
    std::string name;
    Counters counters;
    sgpk::StructureInput structure;
};

struct ConversionError {
    bool ok{true};
    std::string message;
};

ConversionError convertStructure(sgpk::Reader const& reader, std::size_t index,
                                 rupina::structures::ReleaseBlockMap const& map, Policy policy,
                                 StructureResult& out);

} // namespace sgpkconvert
