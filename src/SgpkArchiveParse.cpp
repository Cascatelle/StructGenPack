#include "SgpkArchiveInternal.h"

#include "sgpk/SgpkDetail.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

namespace sgpk {
namespace {

using detail::Cursor;

std::uint64_t volumeOf(StructureRecord const& record) {
    return static_cast<std::uint64_t>(record.info.size[0])
         * static_cast<std::uint64_t>(record.info.size[1])
         * static_cast<std::uint64_t>(record.info.size[2]);
}

bool readStringView(Cursor& cursor, std::string_view& out) {
    std::uint16_t length = 0;
    std::uint8_t const* bytes = nullptr;
    if (!cursor.u16(length) || !cursor.bytes(length, bytes)) return false;
    out = std::string_view(reinterpret_cast<char const*>(bytes), length);
    return true;
}

} // namespace

bool parseManifest(ArchiveState& state) {
    Cursor cursor(state.manifest);
    std::uint16_t major = 0, minor = 0, structureCount = 0;
    if (!cursor.u16(major) || !cursor.u16(minor) || !cursor.u16(structureCount)
        || major != kVersionMajor) {
        return false;
    }
    (void)minor;
    state.structures.clear();
    state.structures.reserve(structureCount);
    for (std::uint16_t index = 0; index < structureCount; ++index) {
        StructureRecord record;
        std::uint64_t cells = 0;
        std::uint32_t chunkCount = 0;
        if (!readStringView(cursor, record.info.name)) return false;
        for (int axis = 0; axis < 3; ++axis) {
            if (!cursor.i32(record.info.min[axis])) return false;
        }
        for (int axis = 0; axis < 3; ++axis) {
            if (!cursor.i32(record.info.size[axis])) return false;
            if (record.info.size[axis] <= 0) return false;
        }
        if (!cursor.u64(cells) || !cursor.u8(record.flags) || !cursor.u32(chunkCount)) return false;
        for (int axis = 0; axis < 3; ++axis) record.gridMin[axis] = record.info.min[axis];
        record.info.cells = cells;
        record.info.chunks = chunkCount;

        if ((record.flags & 1) != 0) {
            std::uint64_t packDelta = 0, offset = 0;
            if (!cursor.varint(packDelta) || !cursor.varint(offset)
                || packDelta > std::numeric_limits<std::uint32_t>::max()
                || offset > std::numeric_limits<std::uint32_t>::max()) {
                return false;
            }
            record.flat = ChunkRef{0, 0, 0, static_cast<std::uint32_t>(packDelta),
                                   static_cast<std::uint32_t>(offset)};
            state.structures.push_back(std::move(record));
            continue;
        }

        auto const cx0 = floorDiv16(record.info.min[0]);
        auto const cy0 = floorDiv16(record.info.min[1]);
        auto const cz0 = floorDiv16(record.info.min[2]);
        auto const cx1 = floorDiv16(record.info.min[0] + record.info.size[0] - 1);
        auto const cy1 = floorDiv16(record.info.min[1] + record.info.size[1] - 1);
        auto const cz1 = floorDiv16(record.info.min[2] + record.info.size[2] - 1);
        if (cx1 < cx0 || cy1 < cy0 || cz1 < cz0) return false;
        auto const gx = cx1 - cx0 + 1;
        auto const gy = cy1 - cy0 + 1;
        auto const gz = cz1 - cz0 + 1;
        auto const bits = static_cast<std::size_t>(gx) * static_cast<std::size_t>(gy)
                        * static_cast<std::size_t>(gz);
        std::uint8_t const* bitmap = nullptr;
        if (!cursor.bytes((bits + 7) / 8, bitmap)) return false;

        std::uint32_t previousPack = 0;
        std::uint32_t previousOffset = 0;
        for (std::size_t bit = 0; bit < bits; ++bit) {
            if (((bitmap[bit >> 3] >> (bit & 7)) & 1) == 0) continue;
            std::uint64_t packDelta = 0, offset = 0;
            if (!cursor.varint(packDelta) || !cursor.varint(offset)) return false;
            auto const packId = previousPack + static_cast<std::uint32_t>(packDelta);
            auto const resolvedOffset = packDelta == 0
                ? previousOffset + static_cast<std::uint32_t>(offset)
                : static_cast<std::uint32_t>(offset);
            auto const rest = bit / static_cast<std::size_t>(gx);
            auto const cx = static_cast<std::int32_t>(bit % static_cast<std::size_t>(gx)) + cx0;
            auto const cz = static_cast<std::int32_t>(rest % static_cast<std::size_t>(gz)) + cz0;
            auto const cy = static_cast<std::int32_t>(rest / static_cast<std::size_t>(gz)) + cy0;
            record.chunks.push_back(ChunkRef{cx, cy, cz, packId, resolvedOffset});
            previousPack = packId;
            previousOffset = resolvedOffset;
        }
        if (record.chunks.size() != chunkCount) return false;
        state.structures.push_back(std::move(record));
    }
    return cursor.remaining() == 0;
}

bool parsePalette(ArchiveState& state, std::span<std::uint8_t const> raw) {
    Cursor first(raw.data(), raw.size());
    std::vector<std::uint32_t> counts;
    counts.reserve(state.structures.size());
    std::size_t totalBytes = 0;
    std::size_t totalItems = 0;
    for (std::size_t structure = 0; structure < state.structures.size(); ++structure) {
        std::uint32_t count = 0;
        if (!first.u32(count)) return false;
        counts.push_back(count);
        if (count > 65535) return false;
        if (totalItems > std::numeric_limits<std::size_t>::max() - count) return false;
        totalItems += count;
        std::size_t previousSize = 0;
        for (std::uint32_t item = 0; item < count; ++item) {
            std::uint64_t common = 0, suffix = 0;
            std::uint8_t const* tail = nullptr;
            if (!first.varint(common) || !first.varint(suffix) || common > previousSize
                || !first.bytes(static_cast<std::size_t>(suffix), tail)) {
                return false;
            }
            if (common > std::numeric_limits<std::size_t>::max() - suffix) return false;
            auto const entrySize = static_cast<std::size_t>(common + suffix);
            if (totalBytes > std::numeric_limits<std::size_t>::max() - entrySize) return false;
            totalBytes += entrySize;
            previousSize = entrySize;
        }
    }
    if (first.remaining() != 0) return false;

    state.paletteBytes.clear();
    state.paletteBytes.reserve(totalBytes);
    state.paletteStates.clear();
    state.paletteStates.reserve(totalItems);
    state.palettes.clear();
    struct Pending {
        std::string_view name;
        std::size_t      statesIndex{};
    };
    std::vector<Pending> pending;
    pending.reserve(totalItems);

    Cursor second(raw.data(), raw.size());
    for (std::size_t structure = 0; structure < state.structures.size(); ++structure) {
        std::uint32_t count = 0;
        if (!second.u32(count)) return false;
        auto& record = state.structures[structure];
        record.paletteBegin = state.paletteStates.size();
        record.paletteCount = count;
        std::vector<std::uint8_t> previous;
        for (std::uint32_t item = 0; item < count; ++item) {
            std::uint64_t common = 0, suffix = 0;
            std::uint8_t const* tail = nullptr;
            if (!second.varint(common) || !second.varint(suffix) || common > previous.size()
                || !second.bytes(static_cast<std::size_t>(suffix), tail)) {
                return false;
            }
            std::vector<std::uint8_t> entry;
            entry.reserve(static_cast<std::size_t>(common + suffix));
            entry.insert(entry.end(), previous.begin(),
                         previous.begin() + static_cast<std::ptrdiff_t>(common));
            entry.insert(entry.end(), tail, tail + suffix);
            auto const offset = state.paletteBytes.size();
            state.paletteBytes.insert(state.paletteBytes.end(), entry.begin(), entry.end());

            Cursor entryCursor(state.paletteBytes.data() + offset, entry.size());
            PaletteView view;
            if (!readStringView(entryCursor, view.name)) return false;
            std::uint16_t stateCount = 0;
            if (!entryCursor.u16(stateCount)) return false;
            std::vector<StateView> states;
            states.reserve(stateCount);
            for (std::uint16_t s = 0; s < stateCount; ++s) {
                StateView value;
                if (!readStringView(entryCursor, value.key) || !entryCursor.u8(value.type)
                    || !readStringView(entryCursor, value.value)) {
                    return false;
                }
                states.push_back(value);
            }
            if (!entryCursor.good() || entryCursor.remaining() != 0) return false;
            state.paletteStates.push_back(std::move(states));
            pending.push_back(Pending{view.name, state.paletteStates.size() - 1});
            previous = std::move(entry);
        }
    }
    if (second.remaining() != 0) return false;

    state.palettes.reserve(pending.size());
    for (auto const& item : pending) {
        auto const& states = state.paletteStates[item.statesIndex];
        std::span<StateView const> span;
        if (!states.empty()) span = std::span<StateView const>(states.data(), states.size());
        state.palettes.push_back(PaletteView{item.name, span});
    }
    return true;
}

} // namespace sgpk
