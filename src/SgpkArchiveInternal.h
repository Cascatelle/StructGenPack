#pragma once

#include "sgpk/SgpkArchive.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace sgpk {

struct ArchiveSource {
    virtual ~ArchiveSource() = default;
    [[nodiscard]] virtual std::uint64_t size() const noexcept = 0;
    [[nodiscard]] virtual Result<void> readAt(std::uint64_t offset, std::size_t size,
                                              std::uint8_t* out) const = 0;
};

struct SectionEntry {
    SectionType    type{};
    std::uint64_t  offset{};
    std::uint64_t  stored{};
    std::uint64_t  raw{};
    std::uint32_t  crc{};
};

struct ChunkRef {
    std::int32_t  cx{};
    std::int32_t  cy{};
    std::int32_t  cz{};
    std::uint32_t packId{};
    std::uint32_t offset{};
};

struct StructureRecord {
    StructureInfoView          info;
    std::int32_t               gridMin[3]{};
    std::uint8_t               flags{};
    ChunkRef                   flat;
    std::vector<ChunkRef>      chunks;
    std::size_t                paletteBegin{};
    std::size_t                paletteCount{};
    std::size_t                liquidBegin{};
    std::size_t                liquidCount{};
    std::size_t                blockEntityBegin{};
    std::size_t                blockEntityCount{};
    std::size_t                containerBegin{};
    std::size_t                containerCount{};
    Edition                    edition{Edition::Unknown};
    std::uint32_t              editionVersion{};
    std::string                sourcePack;
};

struct ContainerRange {
    std::uint64_t  cell{};
    std::size_t    itemBegin{};
    std::size_t    itemCount{};
};

struct PackCacheEntry {
    std::shared_ptr<std::vector<std::uint8_t>> data;
    std::uint64_t                              stamp{};
};

struct ArchiveState {
    std::shared_ptr<ArchiveSource>          source;
    ArchiveReadOptions                      options;
    std::vector<SectionEntry>               sections;
    std::vector<std::uint32_t>              packSections;
    std::vector<StructureRecord>            structures;
    std::vector<std::uint8_t>               manifest;
    std::vector<std::uint8_t>               paletteBytes;
    std::vector<std::vector<StateView>>     paletteStates;
    std::vector<PaletteView>                palettes;
    std::vector<LiquidEntry>                liquids;
    std::vector<std::uint8_t>               blockEntityBytes;
    std::vector<BlockEntityView>            blockEntities;
    std::vector<std::uint8_t>               itemBytes;
    std::vector<ItemView>                   items;
    std::vector<ContainerView>              containers;
    bool                                    hasBlockEntitiesSection{};
    bool                                    hasItemsSection{};

    mutable std::mutex                                              cacheMutex;
    mutable std::unordered_map<std::uint32_t, PackCacheEntry>       packCache;
    mutable std::uint64_t                                           cacheClock{};
    mutable std::size_t                                             cacheBytes{};

    [[nodiscard]] Result<std::vector<std::uint8_t>> readSection(SectionEntry const& entry) const;
    [[nodiscard]] Result<std::shared_ptr<std::vector<std::uint8_t>>> loadPack(
        std::uint32_t packId) const;
    [[nodiscard]] Result<void> verifyAllSections() const;
};

[[nodiscard]] std::int32_t floorDiv16(std::int32_t value) noexcept;
[[nodiscard]] Error makeError(ErrorCode code, std::string message, std::uint64_t offset = 0,
                              std::size_t structure = 0, SectionType section = SectionType::Manifest);

[[nodiscard]] Result<std::shared_ptr<ArchiveState>> openArchive(
    std::shared_ptr<ArchiveSource> source, ArchiveReadOptions const& options);
[[nodiscard]] Result<void> decodeArchive(ArchiveState const& state, std::size_t index,
                                         std::vector<std::int32_t>& grid);
[[nodiscard]] Result<void> visitArchiveChunks(
    ArchiveState const& state, std::size_t index,
    std::function<bool(ChunkView const&)> const& visitor);

[[nodiscard]] bool parseManifest(ArchiveState& state);
[[nodiscard]] bool parsePalette(ArchiveState& state, std::span<std::uint8_t const> raw);
[[nodiscard]] bool parseLiquids(ArchiveState& state, std::span<std::uint8_t const> raw);
[[nodiscard]] bool parseBlockEntities(ArchiveState& state, std::span<std::uint8_t const> raw);
[[nodiscard]] bool parseItems(ArchiveState& state, std::span<std::uint8_t const> raw);
[[nodiscard]] bool parseEditions(ArchiveState& state, std::span<std::uint8_t const> raw);

} // namespace sgpk
