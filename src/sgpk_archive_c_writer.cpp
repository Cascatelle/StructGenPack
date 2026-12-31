#include "sgpk.h"

#include "sgpk/SgpkWriter.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace sgpk;

sgpk_status statusOf(ErrorCode code) {
    switch (code) {
    case ErrorCode::InvalidArgument: return SGPK_ARCHIVE_INVALID_ARGUMENT;
    case ErrorCode::NotFound: return SGPK_ARCHIVE_NOT_FOUND;
    case ErrorCode::ContentNotRequested: return SGPK_ARCHIVE_CONTENT_NOT_REQUESTED;
    case ErrorCode::Io: return SGPK_ARCHIVE_IO;
    case ErrorCode::Corrupt: return SGPK_ARCHIVE_CORRUPT;
    case ErrorCode::UnsupportedVersion: return SGPK_ARCHIVE_UNSUPPORTED_VERSION;
    case ErrorCode::OutOfMemory: return SGPK_ARCHIVE_OUT_OF_MEMORY;
    }
    return SGPK_ARCHIVE_IO;
}

void clearError(sgpk_error* error) {
    if (error == nullptr) return;
    error->code = SGPK_ARCHIVE_OK;
    error->message[0] = '\0';
    error->file_offset = 0;
    error->structure = 0;
}

void setError(sgpk_error* error, Error const& value) {
    if (error == nullptr) return;
    error->code = statusOf(value.code);
    auto const size = value.message.size() < sizeof(error->message) - 1
        ? value.message.size() : sizeof(error->message) - 1;
    std::memcpy(error->message, value.message.data(), size);
    error->message[size] = '\0';
    error->file_offset = value.fileOffset;
    error->structure = value.structure;
}

sgpk_status fail(sgpk_error* error, sgpk_status status, char const* message) {
    if (error != nullptr) {
        error->code = status;
        std::strncpy(error->message, message, sizeof(error->message) - 1);
        error->message[sizeof(error->message) - 1] = '\0';
        error->file_offset = 0;
        error->structure = 0;
    }
    return status;
}

std::string_view textOf(char const* text) {
    return text != nullptr ? std::string_view(text) : std::string_view{};
}

bool volumeOf(sgpk_structure_desc const& source, std::uint64_t& volume) {
    volume = 1;
    for (int axis = 0; axis < 3; ++axis) {
        if (source.size[axis] <= 0
            || volume > UINT64_MAX / static_cast<std::uint64_t>(source.size[axis])) {
            return false;
        }
        volume *= static_cast<std::uint64_t>(source.size[axis]);
    }
    return true;
}

struct PaletteInput {
    std::vector<std::vector<StateView>> states;
    std::vector<PaletteView>            palette;
    StructureDescView                   desc;
};

bool convertDesc(sgpk_structure_desc const& source, PaletteInput& out) {
    if (source.struct_size < sizeof(sgpk_structure_desc)
        || source.abi_version != SGPK_ARCHIVE_ABI_VERSION
        || source.palette_count == 0 || source.palette == nullptr
        || source.edition > static_cast<std::uint8_t>(Edition::Bedrock)) {
        return false;
    }
    out.states.resize(source.palette_count);
    out.palette.resize(source.palette_count);
    for (std::uint32_t p = 0; p < source.palette_count; ++p) {
        auto const& item = source.palette[p];
        if (item.state_count != 0 && item.states == nullptr) return false;
        out.states[p].reserve(item.state_count);
        for (std::uint32_t s = 0; s < item.state_count; ++s) {
            out.states[p].push_back(StateView{textOf(item.states[s].key),
                                              textOf(item.states[s].value),
                                              item.states[s].type});
        }
    }
    for (std::uint32_t p = 0; p < source.palette_count; ++p) {
        out.palette[p] = PaletteView{textOf(source.palette[p].name), out.states[p]};
    }
    out.desc.name = textOf(source.name);
    for (int axis = 0; axis < 3; ++axis) {
        out.desc.min[axis] = source.min[axis];
        out.desc.size[axis] = source.size[axis];
    }
    out.desc.palette = out.palette;
    out.desc.edition = static_cast<Edition>(source.edition);
    out.desc.editionVersion = source.edition_version;
    out.desc.sourcePack = textOf(source.source_pack);
    return true;
}

struct ExtrasInput {
    std::vector<LiquidEntry>        liquids;
    std::vector<BlockEntityView>    entities;
    std::vector<std::vector<ItemView>> itemArrays;
    std::vector<ContainerView>      containers;
};

bool convertExtras(sgpk_structure_desc const& source, ExtrasInput& out) {
    if ((source.liquid_count != 0 && source.liquids == nullptr)
        || (source.block_entity_count != 0 && source.block_entities == nullptr)
        || (source.container_count != 0 && source.containers == nullptr)) {
        return false;
    }
    out.liquids.reserve(source.liquid_count);
    for (std::uint32_t i = 0; i < source.liquid_count; ++i) {
        out.liquids.push_back(LiquidEntry{source.liquids[i].cell, source.liquids[i].palette_id});
    }
    out.entities.reserve(source.block_entity_count);
    for (std::uint32_t i = 0; i < source.block_entity_count; ++i) {
        auto const& entity = source.block_entities[i];
        if (entity.nbt_size != 0 && entity.nbt == nullptr) return false;
        out.entities.push_back(BlockEntityView{
            entity.cell, std::span<std::uint8_t const>(entity.nbt, entity.nbt_size)});
    }
    out.itemArrays.resize(source.container_count);
    out.containers.resize(source.container_count);
    for (std::uint32_t c = 0; c < source.container_count; ++c) {
        auto const& container = source.containers[c];
        if (container.item_count != 0 && container.items == nullptr) return false;
        auto& items = out.itemArrays[c];
        items.reserve(container.item_count);
        for (std::uint32_t i = 0; i < container.item_count; ++i) {
            auto const& item = container.items[i];
            if (item.id == nullptr || (item.data_size != 0 && item.data == nullptr)) return false;
            items.push_back(ItemView{item.slot, textOf(item.id), item.count, item.damage,
                                     std::span<std::uint8_t const>(item.data, item.data_size)});
        }
        out.containers[c] = ContainerView{container.cell, items};
    }
    return true;
}

} // namespace

struct sgpk_archive_writer {
    explicit sgpk_archive_writer(ArchiveWriter value) : writer(std::move(value)) {}
    ArchiveWriter writer;
};

struct sgpk_archive_chunk_sink {
    explicit sgpk_archive_chunk_sink(StructureSink value) : sink(std::move(value)) {}
    StructureSink sink;
};

extern "C" {

sgpk_status sgpk_archive_writer_open(const sgpk_archive_write_desc* desc,
                                     sgpk_archive_writer** out, sgpk_error* error) {
    clearError(error);
    if (desc == nullptr || out == nullptr || desc->struct_size < sizeof(sgpk_archive_write_desc)
        || desc->abi_version != SGPK_ARCHIVE_ABI_VERSION || desc->path == nullptr
        || desc->compression > 2) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 写入参数非法");
    }
    *out = nullptr;
    ArchiveWriteOptions options;
    options.compression = static_cast<Compression>(desc->compression);
    options.content = desc->content == 0 ? Content::All : static_cast<Content>(desc->content);
    options.packTarget = desc->pack_target == 0 ? kDefaultPackTarget
                                                : static_cast<std::size_t>(desc->pack_target);
    auto created = ArchiveWriter::create(std::filesystem::path(desc->path), options);
    if (!created.ok()) {
        setError(error, created.error());
        return statusOf(created.error().code);
    }
    auto handle = std::make_unique<sgpk_archive_writer>(std::move(created).value());
    *out = handle.release();
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_writer_write_structure(sgpk_archive_writer* writer,
                                                const sgpk_structure_desc* structure,
                                                uint32_t encoding, sgpk_error* error) {
    clearError(error);
    if (writer == nullptr || structure == nullptr || encoding > 2) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 写入结构参数非法");
    }
    PaletteInput palette;
    if (!convertDesc(*structure, palette)) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 调色板或结构描述非法");
    }
    ExtrasInput extras;
    if (!convertExtras(*structure, extras)) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 附加内容参数非法");
    }
    std::uint64_t volume = 0;
    if (!volumeOf(*structure, volume)) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 结构尺寸非法");
    }
    std::vector<std::int32_t> fallback;
    std::span<std::int32_t const> grid;
    if (structure->grid != nullptr) {
        grid = std::span<std::int32_t const>(structure->grid, static_cast<std::size_t>(volume));
    } else {
        fallback.assign(static_cast<std::size_t>(volume), -1);
        grid = fallback;
    }
    StructureInputView view{palette.desc, grid, extras.liquids, extras.entities, extras.containers};
    auto result = writer->writer.writeStructure(view, static_cast<Encoding>(encoding));
    if (!result.ok()) {
        setError(error, result.error());
        return statusOf(result.error().code);
    }
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_writer_begin_chunks(sgpk_archive_writer* writer,
                                             const sgpk_structure_desc* structure,
                                             sgpk_archive_chunk_sink** out, sgpk_error* error) {
    clearError(error);
    if (writer == nullptr || structure == nullptr || out == nullptr) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 区块写入器参数非法");
    }
    *out = nullptr;
    PaletteInput palette;
    if (!convertDesc(*structure, palette)) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 调色板或结构描述非法");
    }
    auto sink = writer->writer.beginChunkedStructure(palette.desc);
    if (!sink.ok()) {
        setError(error, sink.error());
        return statusOf(sink.error().code);
    }
    auto handle = std::make_unique<sgpk_archive_chunk_sink>(std::move(sink).value());
    *out = handle.release();
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_writer_finish(sgpk_archive_writer* writer, uint64_t* out_bytes,
                                       sgpk_error* error) {
    clearError(error);
    if (writer == nullptr) return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK writer 为空");
    auto result = writer->writer.finish();
    if (!result.ok()) {
        setError(error, result.error());
        return statusOf(result.error().code);
    }
    if (out_bytes != nullptr) *out_bytes = writer->writer.bytes();
    return SGPK_ARCHIVE_OK;
}

void sgpk_archive_writer_close(sgpk_archive_writer* writer) { delete writer; }

uint64_t sgpk_archive_writer_bytes(const sgpk_archive_writer* writer) {
    return writer != nullptr ? writer->writer.bytes() : 0;
}

sgpk_status sgpk_archive_chunk_sink_write(sgpk_archive_chunk_sink* sink, const int32_t origin[3],
                                          const uint8_t size[3], const int32_t* cells,
                                          size_t cell_count, sgpk_error* error) {
    clearError(error);
    if (sink == nullptr || origin == nullptr || size == nullptr || cells == nullptr) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 区块参数非法");
    }
    BlockChunkView view;
    for (int axis = 0; axis < 3; ++axis) {
        view.origin[axis] = origin[axis];
        view.size[axis] = size[axis];
    }
    view.cells = std::span<std::int32_t const>(cells, cell_count);
    auto result = sink->sink.writeChunk(view);
    if (!result.ok()) {
        setError(error, result.error());
        return statusOf(result.error().code);
    }
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_chunk_sink_liquids(sgpk_archive_chunk_sink* sink,
                                            const sgpk_liquid* liquids, uint32_t count,
                                            sgpk_error* error) {
    clearError(error);
    if (sink == nullptr || (count != 0 && liquids == nullptr)) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 附加层参数非法");
    }
    std::vector<LiquidEntry> values;
    values.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        values.push_back(LiquidEntry{liquids[i].cell, liquids[i].palette_id});
    }
    auto result = sink->sink.writeLiquids(values);
    if (!result.ok()) {
        setError(error, result.error());
        return statusOf(result.error().code);
    }
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_chunk_sink_block_entities(sgpk_archive_chunk_sink* sink,
                                                   const sgpk_block_entity* entities, uint32_t count,
                                                   sgpk_error* error) {
    clearError(error);
    if (sink == nullptr || (count != 0 && entities == nullptr)) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 方块实体参数非法");
    }
    std::vector<BlockEntityView> values;
    values.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        if (entities[i].nbt_size != 0 && entities[i].nbt == nullptr) {
            return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 方块实体 NBT 为空");
        }
        values.push_back(BlockEntityView{
            entities[i].cell, std::span<std::uint8_t const>(entities[i].nbt,
                                                            entities[i].nbt_size)});
    }
    auto result = sink->sink.writeBlockEntities(values);
    if (!result.ok()) {
        setError(error, result.error());
        return statusOf(result.error().code);
    }
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_chunk_sink_containers(sgpk_archive_chunk_sink* sink,
                                               const sgpk_container_input* containers,
                                               uint32_t count, sgpk_error* error) {
    clearError(error);
    if (sink == nullptr || (count != 0 && containers == nullptr)) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 容器参数非法");
    }
    sgpk_structure_desc dummy{};
    dummy.struct_size = sizeof(dummy);
    dummy.abi_version = SGPK_ARCHIVE_ABI_VERSION;
    dummy.container_count = count;
    dummy.containers = containers;
    ExtrasInput extras;
    if (!convertExtras(dummy, extras)) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 容器内容非法");
    }
    auto result = sink->sink.writeContainers(extras.containers);
    if (!result.ok()) {
        setError(error, result.error());
        return statusOf(result.error().code);
    }
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_chunk_sink_commit(sgpk_archive_chunk_sink* sink, sgpk_error* error) {
    clearError(error);
    if (sink == nullptr) return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 区块写入器为空");
    auto result = sink->sink.commit();
    if (!result.ok()) {
        setError(error, result.error());
        return statusOf(result.error().code);
    }
    return SGPK_ARCHIVE_OK;
}

void sgpk_archive_chunk_sink_close(sgpk_archive_chunk_sink* sink) { delete sink; }

} // extern "C"
