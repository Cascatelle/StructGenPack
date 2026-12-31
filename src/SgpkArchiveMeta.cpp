#include "SgpkArchiveInternal.h"

#include "sgpk/SgpkDetail.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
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

bool parseLiquids(ArchiveState& state, std::span<std::uint8_t const> raw) {
    Cursor cursor(raw.data(), raw.size());
    state.liquids.clear();
    for (auto& record : state.structures) {
        std::uint32_t count = 0;
        if (!cursor.u32(count)) return false;
        record.liquidBegin = state.liquids.size();
        record.liquidCount = count;
        auto const volume = volumeOf(record);
        for (std::uint32_t index = 0; index < count; ++index) {
            std::uint64_t cell = 0, paletteId = 0;
            if (!cursor.varint(cell) || !cursor.varint(paletteId)) return false;
            if (cell >= volume || paletteId >= record.paletteCount
                || paletteId > std::numeric_limits<std::uint32_t>::max()) {
                return false;
            }
            state.liquids.push_back(LiquidEntry{static_cast<std::uint32_t>(cell),
                                                static_cast<std::uint32_t>(paletteId)});
        }
    }
    return cursor.remaining() == 0;
}

bool parseBlockEntities(ArchiveState& state, std::span<std::uint8_t const> raw) {
    Cursor cursor(raw.data(), raw.size());
    state.blockEntityBytes.clear();
    state.blockEntityBytes.reserve(raw.size());
    state.blockEntities.clear();
    for (auto& record : state.structures) {
        std::uint32_t count = 0;
        if (!cursor.u32(count)) return false;
        record.blockEntityBegin = state.blockEntities.size();
        record.blockEntityCount = count;
        auto const volume = volumeOf(record);
        for (std::uint32_t index = 0; index < count; ++index) {
            std::uint64_t cell = 0, length = 0;
            std::uint8_t const* bytes = nullptr;
            if (!cursor.varint(cell) || !cursor.varint(length)
                || !cursor.bytes(static_cast<std::size_t>(length), bytes) || cell >= volume) {
                return false;
            }
            auto const offset = state.blockEntityBytes.size();
            state.blockEntityBytes.insert(state.blockEntityBytes.end(), bytes, bytes + length);
            state.blockEntities.push_back(BlockEntityView{
                cell, std::span<std::uint8_t const>(state.blockEntityBytes.data() + offset,
                                                    static_cast<std::size_t>(length))});
        }
    }
    return cursor.remaining() == 0;
}

bool parseItems(ArchiveState& state, std::span<std::uint8_t const> raw) {
    Cursor cursor(raw.data(), raw.size());
    state.itemBytes.clear();
    state.itemBytes.reserve(raw.size());
    state.items.clear();
    state.containers.clear();
    std::vector<ContainerRange> ranges;
    for (auto& record : state.structures) {
        std::uint32_t containerCount = 0;
        if (!cursor.u32(containerCount)) return false;
        record.containerBegin = ranges.size();
        record.containerCount = containerCount;
        auto const volume = volumeOf(record);
        for (std::uint32_t c = 0; c < containerCount; ++c) {
            std::uint64_t cell = 0;
            std::uint32_t itemCount = 0;
            if (!cursor.varint(cell) || !cursor.u32(itemCount) || cell >= volume) return false;
            ContainerRange range;
            range.cell = cell;
            range.itemBegin = state.items.size();
            range.itemCount = itemCount;
            for (std::uint32_t i = 0; i < itemCount; ++i) {
                ItemView item;
                std::uint64_t slot = 0, dataLength = 0;
                std::string_view id;
                std::uint8_t const* data = nullptr;
                if (!cursor.varint(slot) || slot > std::numeric_limits<std::uint32_t>::max()
                    || !readStringView(cursor, id) || !cursor.u16(item.count)
                    || !cursor.u16(item.damage) || !cursor.varint(dataLength)
                    || !cursor.bytes(static_cast<std::size_t>(dataLength), data)) {
                    return false;
                }
                auto const idOffset = state.itemBytes.size();
                state.itemBytes.insert(state.itemBytes.end(), id.begin(), id.end());
                auto const dataOffset = state.itemBytes.size();
                state.itemBytes.insert(state.itemBytes.end(), data, data + dataLength);
                item.slot = static_cast<std::uint32_t>(slot);
                item.id = std::string_view(reinterpret_cast<char const*>(state.itemBytes.data() + idOffset),
                                           id.size());
                item.data = std::span<std::uint8_t const>(state.itemBytes.data() + dataOffset,
                                                          static_cast<std::size_t>(dataLength));
                state.items.push_back(item);
            }
            ranges.push_back(range);
        }
    }
    if (cursor.remaining() != 0) return false;
    state.containers.reserve(ranges.size());
    for (auto const& range : ranges) {
        std::span<ItemView const> items;
        if (range.itemCount != 0) {
            items = std::span<ItemView const>(state.items.data() + range.itemBegin, range.itemCount);
        }
        state.containers.push_back(ContainerView{range.cell, items});
    }
    return true;
}

bool parseEditions(ArchiveState& state, std::span<std::uint8_t const> raw) {
    Cursor cursor(raw.data(), raw.size());
    for (auto& record : state.structures) {
        std::uint8_t edition = 0, flags = 0;
        if (!cursor.u8(edition) || !cursor.u8(flags)
            || edition > static_cast<std::uint8_t>(Edition::Bedrock)) {
            return false;
        }
        record.edition = static_cast<Edition>(edition);
        if ((flags & 1) != 0 && !cursor.u32(record.editionVersion)) return false;
        if ((flags & 2) != 0) {
            std::string_view source;
            if (!readStringView(cursor, source)) return false;
            record.sourcePack.assign(source);
        }
    }
    return cursor.remaining() == 0;
}

} // namespace sgpk
