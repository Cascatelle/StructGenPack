#pragma once

// SGPK 写入器：输入只在调用期间借用，pack 与附加内容直接流入临时文件。

#include "sgpk/SgpkArchive.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

namespace sgpk {

enum class Compression {
    Fast,     // miniz 1 档
    Balanced, // miniz 6 档
    Size,     // miniz 9 档，与旧写端默认一致
};

struct ArchiveWriteOptions {
    Compression compression{Compression::Balanced};
    std::size_t packTarget{kDefaultPackTarget};
    Content     content{Content::All};
};

enum class Encoding {
    Stream,
    Smallest,
    Flat,
};

struct StructureDescView {
    std::string_view                name;
    std::int32_t                    min[3]{};
    std::int32_t                    size[3]{};
    std::span<PaletteView const>    palette;
    Edition                         edition{Edition::Unknown};
    std::uint32_t                   editionVersion{};
    std::string_view                sourcePack;
};

struct StructureInputView {
    StructureDescView                   desc;
    std::span<std::int32_t const>       grid;
    std::span<LiquidEntry const>        liquids;
    std::span<BlockEntityView const>    blockEntities;
    std::span<ContainerView const>      containers;
};

struct BlockChunkView {
    std::int32_t                    origin[3]{};
    std::uint8_t                    size[3]{};
    std::span<std::int32_t const>   cells;
};

struct WriterState;

class StructureSink {
public:
    StructureSink(StructureSink const&) = delete;
    StructureSink& operator=(StructureSink const&) = delete;
    StructureSink(StructureSink&&) noexcept;
    StructureSink& operator=(StructureSink&&) noexcept;
    ~StructureSink();

    [[nodiscard]] Result<void> writeChunk(BlockChunkView const& chunk);
    [[nodiscard]] Result<void> writeChunk(ChunkView const& chunk);
    [[nodiscard]] Result<void> writeLiquids(std::span<LiquidEntry const> liquids);
    [[nodiscard]] Result<void> writeBlockEntities(std::span<BlockEntityView const> entities);
    [[nodiscard]] Result<void> writeContainers(std::span<ContainerView const> containers);
    [[nodiscard]] Result<void> commit();

private:
    friend class ArchiveWriter;
    StructureSink(std::shared_ptr<WriterState> state, std::size_t structureIndex);
    void abandon() noexcept;

    std::shared_ptr<WriterState> mState;
    std::size_t                  mIndex{};
    bool                         mActive{};
    bool                         mLiquidsSet{};
    bool                         mEntitiesSet{};
    bool                         mContainersSet{};
    std::uint32_t                mLiquidCount{};
    std::uint32_t                mEntityCount{};
    std::uint32_t                mContainerCount{};
    std::vector<std::uint8_t>    mLiquidBytes;
    std::vector<std::uint8_t>    mEntityBytes;
    std::vector<std::uint8_t>    mContainerBytes;
};

class ArchiveWriter {
public:
    [[nodiscard]] static Result<ArchiveWriter> create(std::filesystem::path const& path,
                                                      ArchiveWriteOptions options = {});

    ArchiveWriter(ArchiveWriter const&) = delete;
    ArchiveWriter& operator=(ArchiveWriter const&) = delete;
    ArchiveWriter(ArchiveWriter&&) noexcept = default;
    ArchiveWriter& operator=(ArchiveWriter&&) noexcept = default;

    [[nodiscard]] Result<void> writeStructure(StructureInputView const& input,
                                              Encoding encoding = Encoding::Smallest);
    [[nodiscard]] Result<StructureSink> beginChunkedStructure(StructureDescView const& desc);
    [[nodiscard]] Result<void> finish();
    [[nodiscard]] std::size_t bytes() const noexcept;

private:
    friend class StructureSink;
    explicit ArchiveWriter(std::shared_ptr<WriterState> state) noexcept;

    std::shared_ptr<WriterState> mState;
};

} // namespace sgpk
