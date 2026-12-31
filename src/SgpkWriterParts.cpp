#include "sgpk/SgpkWriterParts.h"

#include "sgpk/SgpkDetail.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sgpk::parts {
namespace {

using namespace detail;

std::vector<std::uint8_t> paletteEntryBytes(PaletteItem const& item) {
    std::vector<std::uint8_t> bytes;
    putString(bytes, item.name);
    putU16(bytes, static_cast<std::uint16_t>(item.states.size()));
    for (auto const& state : item.states) {
        putString(bytes, state.key);
        putU8(bytes, state.type);
        putString(bytes, state.value);
    }
    return bytes;
}

// 前缀压缩：与上一条序列化字节的公共前缀只存一次。
void appendFrontCoded(std::vector<std::uint8_t>& out, std::vector<std::uint8_t> const& entry,
                      std::vector<std::uint8_t>& previous) {
    std::size_t common = 0;
    while (common < previous.size() && common < entry.size() && previous[common] == entry[common]) {
        ++common;
    }
    putVarint(out, common);
    putVarint(out, entry.size() - common);
    out.insert(out.end(), entry.begin() + static_cast<std::ptrdiff_t>(common), entry.end());
    previous = entry;
}

} // namespace

std::int32_t floorDiv16(std::int32_t value) {
    return value >= 0 ? value / 16 : -(((-value) + 15) / 16);
}

std::vector<std::uint8_t> encodePaletteSection(std::span<StructureInput const> structures) {
    std::vector<std::uint8_t> out;
    for (auto const& structure : structures) {
        putU32(out, static_cast<std::uint32_t>(structure.palette.size()));
        std::vector<std::uint8_t> previous;
        for (auto const& item : structure.palette) {
            appendFrontCoded(out, paletteEntryBytes(item), previous);
        }
    }
    return out;
}

std::uint64_t hashBytes(std::vector<std::uint8_t> const& body) {
    std::uint64_t hash = 1469598103934665603ull;
    for (auto const byte : body) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::size_t compressedSize(std::vector<std::vector<std::uint8_t>> const& bodies) {
    std::size_t               total = 0;
    for (auto const& body : bodies) total += body.size();
    mz_stream stream{};
    if (mz_deflateInit2(&stream, 1, MZ_DEFLATED, -MZ_DEFAULT_WINDOW_BITS, 9,
                        MZ_DEFAULT_STRATEGY) != MZ_OK) {
        return total;
    }
    std::vector<std::uint8_t> buffer(64 * 1024);
    std::size_t               compressed = 0;
    auto const consume = [&](std::uint8_t const* data, std::size_t size, int flush) -> bool {
        stream.next_in = const_cast<std::uint8_t*>(data);
        stream.avail_in = static_cast<unsigned int>(size);
        for (;;) {
            stream.next_out = buffer.data();
            stream.avail_out = static_cast<unsigned int>(buffer.size());
            auto const status = mz_deflate(&stream, flush);
            if (status != MZ_OK && status != MZ_STREAM_END && status != MZ_BUF_ERROR) return false;
            auto const produced = buffer.size() - stream.avail_out;
            compressed += produced;
            if (status == MZ_STREAM_END) return true;
            if (status == MZ_BUF_ERROR && produced == 0) return false;
            if (flush != MZ_FINISH && stream.avail_in == 0) return true;
        }
    };
    for (auto const& body : bodies) {
        if (!consume(body.data(), body.size(), MZ_NO_FLUSH)) {
            mz_deflateEnd(&stream);
            return total;
        }
    }
    if (!consume(nullptr, 0, MZ_FINISH)) {
        mz_deflateEnd(&stream);
        return total;
    }
    mz_deflateEnd(&stream);
    return compressed;
}

bool encodeExtras(std::span<StructureInput const> structures, ExtraSections& out, std::string& error) {
    for (auto const& structure : structures) {
        auto const volume = structure.volume();
        for (auto const& liquid : structure.liquids) {
            if (liquid.cell >= volume || liquid.paletteId >= structure.palette.size()) {
                error = "结构 " + structure.name + " 的附加层条目越界";
                return false;
            }
        }
        for (auto const& entity : structure.blockEntities) {
            if (entity.cell >= volume) {
                error = "结构 " + structure.name + " 的方块实体下标越界";
                return false;
            }
        }
        putU32(out.liquid, static_cast<std::uint32_t>(structure.liquids.size()));
        for (auto const& liquid : structure.liquids) {
            putVarint(out.liquid, liquid.cell);
            putVarint(out.liquid, liquid.paletteId);
        }
        putU32(out.blockEntity, static_cast<std::uint32_t>(structure.blockEntities.size()));
        for (auto const& entity : structure.blockEntities) {
            putVarint(out.blockEntity, entity.cell);
            putVarint(out.blockEntity, entity.nbt.size());
            out.blockEntity.insert(out.blockEntity.end(), entity.nbt.begin(), entity.nbt.end());
        }
        out.anyLiquid      = out.anyLiquid || !structure.liquids.empty();
        out.anyBlockEntity = out.anyBlockEntity || !structure.blockEntities.empty();

        // 1.2：版本方言与容器物品
        std::uint8_t editionFlags = 0;
        if (structure.editionVersion != 0) editionFlags |= 1;
        if (!structure.sourcePack.empty()) editionFlags |= 2;
        putU8(out.edition, static_cast<std::uint8_t>(structure.edition));
        putU8(out.edition, editionFlags);
        if ((editionFlags & 1) != 0) putU32(out.edition, structure.editionVersion);
        if ((editionFlags & 2) != 0) putString(out.edition, structure.sourcePack);
        out.anyEdition = out.anyEdition || structure.edition != Edition::Unknown
                      || editionFlags != 0;

        for (auto const& container : structure.containers) {
            if (container.cell >= volume) {
                error = "结构 " + structure.name + " 的容器下标越界";
                return false;
            }
        }
        putU32(out.items, static_cast<std::uint32_t>(structure.containers.size()));
        for (auto const& container : structure.containers) {
            putVarint(out.items, container.cell);
            putU32(out.items, static_cast<std::uint32_t>(container.items.size()));
            for (auto const& item : container.items) {
                putVarint(out.items, item.slot);
                putString(out.items, item.id);
                putU16(out.items, item.count);
                putU16(out.items, item.damage);
                putVarint(out.items, item.data.size());
                out.items.insert(out.items.end(), item.data.begin(), item.data.end());
            }
        }
        out.anyItems = out.anyItems || !structure.containers.empty();
    }
    return true;
}

} // namespace sgpk::parts
