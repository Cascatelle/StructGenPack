#include "SgpkWriterInternal.h"

#include "sgpk/SgpkWriterParts.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace sgpk {
namespace {

int compressionLevel(Compression compression) {
    switch (compression) {
    case Compression::Fast: return 1;
    case Compression::Balanced: return 6;
    case Compression::Size: return 9;
    }
    return 6;
}

std::uint64_t volumeOf(std::int32_t const size[3], bool& ok) {
    std::uint64_t volume = 1;
    for (int axis = 0; axis < 3; ++axis) {
        if (size[axis] <= 0
            || volume > std::numeric_limits<std::uint64_t>::max()
                            / static_cast<std::uint64_t>(size[axis])) {
            ok = false;
            return 0;
        }
        volume *= static_cast<std::uint64_t>(size[axis]);
    }
    ok = true;
    return volume;
}

Result<void> writeRawSection(DeflateSection& section, std::uint32_t count,
                             std::vector<std::uint8_t> const& bytes,
                             std::size_t priorStructures) {
    if (count == 0 && !section.started()) return {};
    auto const wasStarted = section.started();
    auto started = section.start();
    if (!started.ok()) return started;
    if (!wasStarted) {
        for (std::size_t i = 0; i < priorStructures; ++i) {
            auto zero = section.writeU32(0);
            if (!zero.ok()) return zero;
        }
    }
    auto wrote = section.writeU32(count);
    if (!wrote.ok()) return wrote;
    return section.write(bytes);
}

bool validPalette(PaletteView const& item, std::string& error) {
    if (item.name.size() > 65535 || item.states.size() > 65535) {
        error = "SGPK 调色板字符串或状态数超过 65535";
        return false;
    }
    for (auto const& state : item.states) {
        if (state.key.size() > 65535 || state.value.size() > 65535) {
            error = "SGPK 调色板状态字符串超过 65535 字节";
            return false;
        }
    }
    return true;
}

std::vector<std::uint8_t> paletteEntry(PaletteView const& item) {
    std::vector<std::uint8_t> bytes;
    detail::putString(bytes, std::string(item.name));
    detail::putU16(bytes, static_cast<std::uint16_t>(item.states.size()));
    for (auto const& state : item.states) {
        detail::putString(bytes, std::string(state.key));
        detail::putU8(bytes, state.type);
        detail::putString(bytes, std::string(state.value));
    }
    return bytes;
}

} // namespace

WriterState::WriterState(std::filesystem::path path, ArchiveWriteOptions settings)
    : target(std::move(path)),
      options(settings),
      level(compressionLevel(settings.compression)),
      body(target, "body"),
      paletteSection(target, "palette", level),
      liquidSection(target, "liquid", level),
      blockEntitySection(target, "entities", level),
      editionSection(target, "edition", level),
      itemsSection(target, "items", level) {}

Result<void> WriterState::fail(Error error) {
    if (!failed) {
        failed = true;
        failure = error.message;
    }
    return error;
}

Result<void> WriterState::flushPack() {
    if (pack.empty()) return {};
    if (pack.size() > std::numeric_limits<std::uint32_t>::max()) {
        return fail(makeError(ErrorCode::InvalidArgument, "SGPK 单个 pack 超过 4 GiB"));
    }
    std::vector<std::uint8_t> stored;
    if (!detail::deflateRawLevel(pack.data(), pack.size(), stored, level)) {
        return fail(makeError(ErrorCode::Io, "SGPK pack 压缩失败"));
    }
    auto record = body.appendBytes(SectionType::Pack, stored, pack.size());
    if (!record.ok()) return fail(record.error());
    packRecords.push_back(record.value());
    pack.clear();
    dedup.clear();
    return {};
}

Result<ChunkRef> WriterState::emitBody(std::vector<std::uint8_t> const& bodyBytes) {
    if (failed) return makeError(ErrorCode::Io, failure);
    if (bodyBytes.size() > std::numeric_limits<std::uint32_t>::max()) {
        auto error = makeError(ErrorCode::InvalidArgument, "SGPK 区块记录超过 4 GiB");
        (void)fail(error);
        return error;
    }
    auto const hash = parts::hashBytes(bodyBytes);
    auto const found = [&]() -> std::uint32_t {
        auto it = dedup.find(hash);
        if (it == dedup.end()) return 0xFFFFFFFFu;
        for (auto const& entry : it->second) {
            if (entry.length == bodyBytes.size()
                && std::memcmp(pack.data() + entry.offset, bodyBytes.data(), entry.length) == 0) {
                return entry.offset;
            }
        }
        return 0xFFFFFFFFu;
    }();
    bool inlineNow = found == 0xFFFFFFFFu;
    std::vector<std::uint8_t> emit;
    if (inlineNow) {
        emit = bodyBytes;
    } else {
        emit.push_back(4);
        detail::putVarint(emit, found);
    }
    if (!pack.empty() && pack.size() + emit.size() > options.packTarget) {
        auto flushed = flushPack();
        if (!flushed.ok()) return flushed.error();
        inlineNow = true;
        emit = bodyBytes;
    }
    if (pack.size() > std::numeric_limits<std::uint32_t>::max()) {
        auto error = makeError(ErrorCode::InvalidArgument, "SGPK pack 偏移超过 4 GiB");
        (void)fail(error);
        return error;
    }
    ChunkRef ref{0, 0, 0, static_cast<std::uint32_t>(packRecords.size()),
                 static_cast<std::uint32_t>(pack.size())};
    if (inlineNow) {
        dedup[hash].push_back(DedupEntry{ref.offset, static_cast<std::uint32_t>(bodyBytes.size())});
    }
    pack.insert(pack.end(), emit.begin(), emit.end());
    return ref;
}

Result<void> validateDesc(StructureDescView const& desc, std::uint64_t& volume,
                          std::uint32_t& paletteStateCount) {
    bool ok = false;
    volume = volumeOf(desc.size, ok);
    if (!ok) return makeError(ErrorCode::InvalidArgument, "结构尺寸非法或体积溢出");
    if (desc.palette.empty() || desc.palette.size() > 65535) {
        return makeError(ErrorCode::InvalidArgument, "结构调色板为空或超过 65535 项");
    }
    if (desc.name.size() > 65535 || desc.sourcePack.size() > 65535) {
        return makeError(ErrorCode::InvalidArgument, "结构名或 sourcePack 超过 65535 字节");
    }
    if (static_cast<std::uint8_t>(desc.edition) > static_cast<std::uint8_t>(Edition::Bedrock)) {
        return makeError(ErrorCode::InvalidArgument, "edition 取值非法");
    }
    paletteStateCount = 0;
    for (auto const& item : desc.palette) {
        std::string error;
        if (!validPalette(item, error)) return makeError(ErrorCode::InvalidArgument, error);
        if (paletteStateCount > std::numeric_limits<std::uint32_t>::max() - item.states.size()) {
            return makeError(ErrorCode::InvalidArgument, "调色板状态总数溢出");
        }
        paletteStateCount += static_cast<std::uint32_t>(item.states.size());
    }
    return {};
}

Result<void> writePalette(WriterState& state, StructureDescView const& desc) {
    auto started = state.paletteSection.start();
    if (!started.ok()) return state.fail(started.error());
    auto wrote = state.paletteSection.writeU32(static_cast<std::uint32_t>(desc.palette.size()));
    if (!wrote.ok()) return state.fail(wrote.error());
    std::vector<std::uint8_t> previous;
    for (auto const& item : desc.palette) {
        auto const entry = paletteEntry(item);
        std::size_t common = 0;
        while (common < previous.size() && common < entry.size() && previous[common] == entry[common]) {
            ++common;
        }
        auto result = state.paletteSection.writeVarint(common);
        if (result.ok()) result = state.paletteSection.writeVarint(entry.size() - common);
        if (result.ok()) {
            result = state.paletteSection.write(
                std::span<std::uint8_t const>(entry.data() + common, entry.size() - common));
        }
        if (!result.ok()) return state.fail(result.error());
        previous = entry;
    }
    return {};
}

Result<void> writeLiquids(WriterState& state, std::span<LiquidEntry const> liquids,
                          std::uint64_t volume, std::uint32_t paletteCount,
                          std::size_t priorStructures) {
    if (liquids.empty() && !state.liquidSection.started()) return {};
    auto const wasStarted = state.liquidSection.started();
    auto started = state.liquidSection.start();
    if (!started.ok()) return state.fail(started.error());
    if (!wasStarted) {
        for (std::size_t i = 0; i < priorStructures; ++i) {
            auto zero = state.liquidSection.writeU32(0);
            if (!zero.ok()) return state.fail(zero.error());
        }
    }
    auto result = state.liquidSection.writeU32(static_cast<std::uint32_t>(liquids.size()));
    if (!result.ok()) return state.fail(result.error());
    for (auto const& liquid : liquids) {
        if (liquid.cell >= volume || liquid.paletteId >= paletteCount) {
            return state.fail(makeError(ErrorCode::InvalidArgument, "附加层条目越界"));
        }
        result = state.liquidSection.writeVarint(liquid.cell);
        if (result.ok()) result = state.liquidSection.writeVarint(liquid.paletteId);
        if (!result.ok()) return state.fail(result.error());
    }
    state.anyLiquid = state.anyLiquid || !liquids.empty();
    return {};
}

Result<void> writeBlockEntities(WriterState& state, std::span<BlockEntityView const> entities,
                                std::uint64_t volume, std::size_t priorStructures) {
    if (entities.empty() && !state.blockEntitySection.started()) return {};
    auto const wasStarted = state.blockEntitySection.started();
    auto started = state.blockEntitySection.start();
    if (!started.ok()) return state.fail(started.error());
    if (!wasStarted) {
        for (std::size_t i = 0; i < priorStructures; ++i) {
            auto zero = state.blockEntitySection.writeU32(0);
            if (!zero.ok()) return state.fail(zero.error());
        }
    }
    auto result = state.blockEntitySection.writeU32(static_cast<std::uint32_t>(entities.size()));
    if (!result.ok()) return state.fail(result.error());
    for (auto const& entity : entities) {
        if (entity.cell >= volume) {
            return state.fail(makeError(ErrorCode::InvalidArgument, "方块实体条目越界"));
        }
        result = state.blockEntitySection.writeVarint(entity.cell);
        if (result.ok()) result = state.blockEntitySection.writeVarint(entity.nbt.size());
        if (result.ok()) result = state.blockEntitySection.write(entity.nbt);
        if (!result.ok()) return state.fail(result.error());
    }
    state.anyBlockEntity = state.anyBlockEntity || !entities.empty();
    return {};
}

Result<void> writeContainers(WriterState& state, std::span<ContainerView const> containers,
                             std::uint64_t volume, std::size_t priorStructures) {
    if (containers.empty() && !state.itemsSection.started()) return {};
    auto const wasStarted = state.itemsSection.started();
    auto started = state.itemsSection.start();
    if (!started.ok()) return state.fail(started.error());
    if (!wasStarted) {
        for (std::size_t i = 0; i < priorStructures; ++i) {
            auto zero = state.itemsSection.writeU32(0);
            if (!zero.ok()) return state.fail(zero.error());
        }
    }
    auto result = state.itemsSection.writeU32(static_cast<std::uint32_t>(containers.size()));
    if (!result.ok()) return state.fail(result.error());
    for (auto const& container : containers) {
        if (container.cell >= volume) {
            return state.fail(makeError(ErrorCode::InvalidArgument, "容器条目越界"));
        }
        result = state.itemsSection.writeVarint(container.cell);
        if (result.ok()) result = state.itemsSection.writeU32(static_cast<std::uint32_t>(container.items.size()));
        for (auto const& item : container.items) {
            if (!result.ok()) break;
            if (item.id.size() > 65535 || item.damage > 0xFFFFu) {
                return state.fail(makeError(ErrorCode::InvalidArgument, "物品字段非法"));
            }
            result = state.itemsSection.writeVarint(item.slot);
            if (result.ok()) result = state.itemsSection.writeString(item.id);
            if (result.ok()) result = state.itemsSection.writeU16(item.count);
            if (result.ok()) result = state.itemsSection.writeU16(item.damage);
            if (result.ok()) result = state.itemsSection.writeVarint(item.data.size());
            if (result.ok()) result = state.itemsSection.write(item.data);
        }
        if (!result.ok()) return state.fail(result.error());
    }
    state.anyItems = state.anyItems || !containers.empty();
    return {};
}

Result<void> writeEdition(WriterState& state, StructureDescView const& desc,
                          std::size_t priorStructures) {
    std::uint8_t const flags = (desc.editionVersion != 0 ? 1 : 0)
                             | (!desc.sourcePack.empty() ? 2 : 0);
    if (!state.editionSection.started() && desc.edition == Edition::Unknown && flags == 0) {
        return {};
    }
    auto const wasStarted = state.editionSection.started();
    auto started = state.editionSection.start();
    if (!started.ok()) return state.fail(started.error());
    if (!wasStarted) {
        for (std::size_t i = 0; i < priorStructures; ++i) {
            auto one = state.editionSection.writeU8(0);
            if (one.ok()) one = state.editionSection.writeU8(0);
            if (!one.ok()) return state.fail(one.error());
        }
    }
    auto result = state.editionSection.writeU8(static_cast<std::uint8_t>(desc.edition));
    if (result.ok()) result = state.editionSection.writeU8(flags);
    if (result.ok() && (flags & 1) != 0) result = state.editionSection.writeU32(desc.editionVersion);
    if (result.ok() && (flags & 2) != 0) result = state.editionSection.writeString(desc.sourcePack);
    if (!result.ok()) return state.fail(result.error());
    state.anyEdition = state.anyEdition || desc.edition != Edition::Unknown || flags != 0;
    return {};
}

Result<void> finalizeStructure(WriterState& state, std::size_t index,
                               std::span<LiquidEntry const> liquids,
                               std::span<BlockEntityView const> entities,
                               std::span<ContainerView const> containers) {
    auto& out = state.structures[index];
    bool ok = false;
    auto const volume = volumeOf(out.size, ok);
    // 调色板/版本由调用方在本函数前直接写入，这里只写附加内容与标记。
    if (!ok) return state.fail(makeError(ErrorCode::InvalidArgument, "结构尺寸非法"));
    auto result = writeLiquids(state, liquids, volume, out.paletteCount, index);
    if (!result.ok()) return result;
    if (hasContent(state.options.content, Content::BlockEntities)) {
        result = writeBlockEntities(state, entities, volume, index);
        if (!result.ok()) return result;
    }
    if (hasContent(state.options.content, Content::Items)) {
        result = writeContainers(state, containers, volume, index);
        if (!result.ok()) return result;
    }
    out.committed = true;
    return {};
}

Result<void> finalizeSink(WriterState& state, std::size_t index,
                          std::vector<std::uint8_t> const& liquidBytes,
                          std::vector<std::uint8_t> const& entityBytes,
                          std::vector<std::uint8_t> const& containerBytes,
                          std::uint32_t liquidCount, std::uint32_t entityCount,
                          std::uint32_t containerCount) {
    auto result = writeRawSection(state.liquidSection, liquidCount, liquidBytes, index);
    if (!result.ok()) return state.fail(result.error());
    state.anyLiquid = state.anyLiquid || liquidCount != 0;
    if (hasContent(state.options.content, Content::BlockEntities)) {
        result = writeRawSection(state.blockEntitySection, entityCount, entityBytes, index);
        if (!result.ok()) return state.fail(result.error());
        state.anyBlockEntity = state.anyBlockEntity || entityCount != 0;
    }
    if (hasContent(state.options.content, Content::Items)) {
        result = writeRawSection(state.itemsSection, containerCount, containerBytes, index);
        if (!result.ok()) return state.fail(result.error());
        state.anyItems = state.anyItems || containerCount != 0;
    }
    state.structures[index].committed = true;
    return {};
}

} // namespace sgpk
