#pragma once

#include "sgpk/SgpkWriter.h"

#include "SgpkArchiveInternal.h"
#include "sgpk/SgpkDetail.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace sgpk {

struct WriterSectionRecord {
    SectionType    type{};
    std::uint64_t  bodyOffset{};
    std::uint64_t  stored{};
    std::uint64_t  raw{};
    std::uint32_t  crc{};
};

struct WriterStructureOut {
    std::string                 name;
    std::int32_t                min[3]{};
    std::int32_t                size[3]{};
    std::int32_t                gridMin[3]{};
    std::uint64_t               nonDefault{};
    std::uint8_t                flags{};
    ChunkRef                    flat;
    std::vector<ChunkRef>       chunks;
    std::vector<std::uint8_t>   bitmap;
    std::uint32_t               paletteCount{};
    std::size_t                 chunkCount{};
    bool                        committed{};
};

struct WriterChunkLayout {
    std::int32_t cx0{};
    std::int32_t cy0{};
    std::int32_t cz0{};
    std::int32_t gx{};
    std::int32_t gy{};
    std::int32_t gz{};
    std::size_t  bits{};
};

[[nodiscard]] std::filesystem::path makeTempPath(std::filesystem::path const& target,
                                                  char const* tag);
[[nodiscard]] Result<void> atomicReplace(std::filesystem::path const& source,
                                         std::filesystem::path const& target);

class DeflateSection {
public:
    DeflateSection(std::filesystem::path const& target, char const* tag, int level);
    DeflateSection(DeflateSection const&) = delete;
    DeflateSection& operator=(DeflateSection const&) = delete;
    ~DeflateSection();

    [[nodiscard]] Result<void> start();
    [[nodiscard]] Result<void> write(std::span<std::uint8_t const> bytes);
    [[nodiscard]] Result<void> writeU8(std::uint8_t value);
    [[nodiscard]] Result<void> writeU16(std::uint16_t value);
    [[nodiscard]] Result<void> writeU32(std::uint32_t value);
    [[nodiscard]] Result<void> writeVarint(std::uint64_t value);
    [[nodiscard]] Result<void> writeString(std::string_view text);
    [[nodiscard]] Result<void> finish();

    [[nodiscard]] bool started() const noexcept { return mStarted; }
    [[nodiscard]] bool finished() const noexcept { return mFinished; }
    [[nodiscard]] std::uint64_t rawSize() const noexcept { return mRaw; }
    [[nodiscard]] std::uint64_t storedSize() const noexcept { return mStored; }
    [[nodiscard]] std::uint32_t crc() const noexcept { return mCrc; }
    [[nodiscard]] std::filesystem::path const& path() const noexcept { return mPath; }

private:
    [[nodiscard]] Result<void> writeOutput(std::span<std::uint8_t const> bytes);

    std::filesystem::path             mPath;
    std::ofstream                     mOut;
    mz_stream                         mStream{};
    std::vector<std::uint8_t>         mBuffer;
    int                               mLevel{};
    bool                              mStarted{};
    bool                              mFinished{};
    bool                              mStreamOpen{};
    std::uint64_t                     mRaw{};
    std::uint64_t                     mStored{};
    std::uint32_t                     mCrc{};
};

class BodyFile {
public:
    BodyFile(std::filesystem::path const& target, char const* tag);
    BodyFile(BodyFile const&) = delete;
    BodyFile& operator=(BodyFile const&) = delete;
    ~BodyFile();

    [[nodiscard]] Result<void> open();
    [[nodiscard]] Result<void> append(std::uint8_t const* data, std::size_t size);
    [[nodiscard]] Result<WriterSectionRecord> appendBytes(SectionType type,
                                                          std::span<std::uint8_t const> bytes,
                                                          std::uint64_t rawSize);
    [[nodiscard]] Result<WriterSectionRecord> appendSection(SectionType type,
                                                            DeflateSection const& section);
    [[nodiscard]] Result<void> flush();
    [[nodiscard]] std::filesystem::path const& path() const noexcept { return mPath; }

private:
    std::filesystem::path  mPath;
    std::ofstream          mOut;
    std::uint64_t          mSize{};
};

struct DedupEntry {
    std::uint32_t offset{};
    std::uint32_t length{};
};

struct WriterState {
    explicit WriterState(std::filesystem::path path, ArchiveWriteOptions settings);

    std::filesystem::path                  target;
    ArchiveWriteOptions                    options;
    int                                    level{};
    BodyFile                               body;
    DeflateSection                         paletteSection;
    DeflateSection                         liquidSection;
    DeflateSection                         blockEntitySection;
    DeflateSection                         editionSection;
    DeflateSection                         itemsSection;
    bool                                   anyLiquid{};
    bool                                   anyBlockEntity{};
    bool                                   anyEdition{};
    bool                                   anyItems{};
    std::vector<WriterSectionRecord>       packRecords;
    std::vector<WriterStructureOut>        structures;
    std::vector<std::uint8_t>              pack;
    std::unordered_map<std::uint64_t, std::vector<DedupEntry>> dedup;
    std::size_t                            openSink{static_cast<std::size_t>(-1)};
    bool                                   failed{};
    bool                                   finished{};
    std::string                            failure;
    std::uint64_t                          bytesWritten{};

    [[nodiscard]] Result<ChunkRef> emitBody(std::vector<std::uint8_t> const& bodyBytes);
    [[nodiscard]] Result<void> flushPack();
    [[nodiscard]] Result<void> fail(Error error);
};

[[nodiscard]] Result<void> writePalette(WriterState& state, StructureDescView const& desc);
[[nodiscard]] Result<void> writeLiquids(WriterState& state, std::span<LiquidEntry const> liquids,
                                        std::uint64_t volume, std::uint32_t paletteCount,
                                        std::size_t priorStructures);
[[nodiscard]] Result<void> writeBlockEntities(WriterState& state,
                                              std::span<BlockEntityView const> entities,
                                              std::uint64_t volume, std::size_t priorStructures);
[[nodiscard]] Result<void> writeContainers(WriterState& state,
                                           std::span<ContainerView const> containers,
                                           std::uint64_t volume, std::size_t priorStructures);
[[nodiscard]] Result<void> writeEdition(WriterState& state, StructureDescView const& desc,
                                        std::size_t priorStructures);
[[nodiscard]] Result<void> finalizeStructure(WriterState& state, std::size_t index,
                                             std::span<LiquidEntry const> liquids,
                                             std::span<BlockEntityView const> entities,
                                             std::span<ContainerView const> containers);
[[nodiscard]] Result<void> finalizeSink(WriterState& state, std::size_t index,
                                        std::vector<std::uint8_t> const& liquidBytes,
                                        std::vector<std::uint8_t> const& entityBytes,
                                        std::vector<std::uint8_t> const& containerBytes,
                                        std::uint32_t liquidCount,
                                        std::uint32_t entityCount,
                                        std::uint32_t containerCount);
[[nodiscard]] Result<void> finishWriter(WriterState& state);
[[nodiscard]] Result<void> validateDesc(StructureDescView const& desc, std::uint64_t& volume,
                                        std::uint32_t& paletteStateCount);
[[nodiscard]] bool makeChunkLayout(WriterStructureOut const& out, WriterChunkLayout& layout);
[[nodiscard]] bool chunkCrop(WriterStructureOut const& out, std::int32_t cx, std::int32_t cy,
                             std::int32_t cz, std::int32_t origin[3], std::uint8_t size[3]);
[[nodiscard]] Result<void> validateExtras(std::uint64_t volume, std::uint32_t paletteCount,
                                          std::span<LiquidEntry const> liquids,
                                          std::span<BlockEntityView const> entities,
                                          std::span<ContainerView const> containers);

} // namespace sgpk
