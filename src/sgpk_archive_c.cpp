#include "sgpk.h"

#include "sgpk/SgpkArchive.h"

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

sgpk_string_view viewOf(std::string_view text) {
    return sgpk_string_view{text.data(), text.size()};
}

} // namespace

struct sgpk_archive {
    explicit sgpk_archive(Archive value) : archive(std::move(value)) {}

    Archive                                                        archive;
    std::vector<sgpk_structure_info_view>                          infos;
    std::vector<sgpk_structure_meta>                               metas;
    std::vector<std::vector<sgpk_palette_view>>                    palettes;
    std::vector<std::vector<std::vector<sgpk_state_view>>>         stateArrays;
    std::vector<std::vector<sgpk_liquid>>                          liquids;
    std::vector<std::vector<sgpk_block_entity_view>>               blockEntities;
    std::vector<std::vector<sgpk_container_view>>                  containers;
    std::vector<std::vector<std::vector<sgpk_item_view>>>          itemArrays;
    bool                                                           built{};

    bool build() {
        auto const count = archive.structureCount();
        infos.resize(count);
        metas.resize(count);
        palettes.resize(count);
        stateArrays.resize(count);
        liquids.resize(count);
        blockEntities.resize(count);
        containers.resize(count);
        itemArrays.resize(count);
        for (std::size_t index = 0; index < count; ++index) {
            auto view = archive.structure(index);
            if (!view) return false;
            auto const info = view->info();
            infos[index] = sgpk_structure_info_view{
                viewOf(info.name), {info.min[0], info.min[1], info.min[2]},
                {info.size[0], info.size[1], info.size[2]}, info.cells, info.chunks};
            metas[index] = sgpk_structure_meta{static_cast<std::uint8_t>(view->edition()),
                                               view->editionVersion(), viewOf(view->sourcePack())};
            auto blocks = view->blocks();
            if (blocks) {
                auto const palette = blocks->palette();
                stateArrays[index].resize(palette.size());
                palettes[index].resize(palette.size());
                for (std::size_t p = 0; p < palette.size(); ++p) {
                    auto& targetStates = stateArrays[index][p];
                    targetStates.reserve(palette[p].states.size());
                    for (auto const& state : palette[p].states) {
                        targetStates.push_back(sgpk_state_view{viewOf(state.key), viewOf(state.value),
                                                               state.type});
                    }
                    palettes[index][p] = sgpk_palette_view{
                        viewOf(palette[p].name),
                        targetStates.empty() ? nullptr : targetStates.data(),
                        targetStates.size()};
                }
                liquids[index].reserve(blocks->liquids().size());
                for (auto const& liquid : blocks->liquids()) {
                    liquids[index].push_back(sgpk_liquid{liquid.cell, liquid.paletteId});
                }
            }
            auto entities = view->blockEntities();
            if (entities) {
                blockEntities[index].reserve(entities->size());
                for (auto const& entity : *entities) {
                    blockEntities[index].push_back(sgpk_block_entity_view{
                        entity.cell, entity.nbt.data(), entity.nbt.size()});
                }
            }
            auto containerViews = view->containers();
            if (containerViews) {
                itemArrays[index].resize(containerViews->size());
                containers[index].resize(containerViews->size());
                for (std::size_t c = 0; c < containerViews->size(); ++c) {
                    auto const& source = (*containerViews)[c];
                    auto& targetItems = itemArrays[index][c];
                    targetItems.reserve(source.items.size());
                    for (auto const& item : source.items) {
                        targetItems.push_back(sgpk_item_view{
                            item.slot, viewOf(item.id), item.count, item.damage, item.data.data(),
                            item.data.size()});
                    }
                    containers[index][c] = sgpk_container_view{
                        source.cell,
                        targetItems.empty() ? nullptr : targetItems.data(),
                        targetItems.size()};
                }
            }
        }
        built = true;
        return true;
    }
};

extern "C" {

sgpk_status sgpk_archive_open(const sgpk_archive_open_desc* desc, sgpk_archive** out,
                              sgpk_error* error) {
    clearError(error);
    if (desc == nullptr || out == nullptr || desc->struct_size < sizeof(sgpk_archive_open_desc)
        || desc->abi_version != SGPK_ARCHIVE_ABI_VERSION || desc->integrity > 1
        || (desc->path == nullptr) == (desc->memory == nullptr)) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 打开参数非法");
    }
    *out = nullptr;
    ArchiveReadOptions options;
    options.content = static_cast<Content>(desc->content);
    options.integrity = static_cast<Integrity>(desc->integrity);
    options.packCacheBytes = desc->pack_cache_bytes == 0 ? (8u << 20)
                                                         : static_cast<std::size_t>(desc->pack_cache_bytes);
    Result<Archive> opened = desc->path != nullptr
        ? Archive::open(std::filesystem::path(desc->path), options)
        : Archive::openBorrowed(std::span<std::uint8_t const>(desc->memory, desc->memory_size),
                                options);
    if (!opened.ok()) {
        setError(error, opened.error());
        return statusOf(opened.error().code);
    }
    auto handle = std::make_unique<sgpk_archive>(std::move(opened).value());
    if (!handle->build()) {
        return fail(error, SGPK_ARCHIVE_OUT_OF_MEMORY, "SGPK 无法建立 C 视图");
    }
    *out = handle.release();
    return SGPK_ARCHIVE_OK;
}

void sgpk_archive_close(sgpk_archive* archive) { delete archive; }

size_t sgpk_archive_structure_count(const sgpk_archive* archive) {
    return archive != nullptr ? archive->archive.structureCount() : 0;
}

size_t sgpk_archive_pack_count(const sgpk_archive* archive) {
    return archive != nullptr ? archive->archive.packCount() : 0;
}

sgpk_status sgpk_archive_structure_at(const sgpk_archive* archive, size_t index,
                                      sgpk_structure_info_view* out, sgpk_error* error) {
    clearError(error);
    if (archive == nullptr || out == nullptr || index >= archive->infos.size()) {
        return fail(error, SGPK_ARCHIVE_NOT_FOUND, "SGPK 结构下标越界");
    }
    *out = archive->infos[index];
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_structure_meta(const sgpk_archive* archive, size_t index,
                                        sgpk_structure_meta* out, sgpk_error* error) {
    clearError(error);
    if (archive == nullptr || out == nullptr || index >= archive->metas.size()) {
        return fail(error, SGPK_ARCHIVE_NOT_FOUND, "SGPK 结构下标越界");
    }
    *out = archive->metas[index];
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_palette(const sgpk_archive* archive, size_t index,
                                 sgpk_palette_span* out, sgpk_error* error) {
    clearError(error);
    if (archive == nullptr || out == nullptr || index >= archive->palettes.size()) {
        return fail(error, SGPK_ARCHIVE_NOT_FOUND, "SGPK 结构下标越界");
    }
    auto view = archive->archive.structure(index);
    if (!view || !view->blocks()) {
        return fail(error, SGPK_ARCHIVE_CONTENT_NOT_REQUESTED, "SGPK 未请求 Blocks");
    }
    auto const& palette = archive->palettes[index];
    *out = sgpk_palette_span{palette.empty() ? nullptr : palette.data(), palette.size()};
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_liquids(const sgpk_archive* archive, size_t index,
                                 const sgpk_liquid** out, size_t* count, sgpk_error* error) {
    clearError(error);
    if (archive == nullptr || out == nullptr || count == nullptr || index >= archive->liquids.size()) {
        return fail(error, SGPK_ARCHIVE_NOT_FOUND, "SGPK 结构下标越界");
    }
    auto view = archive->archive.structure(index);
    if (!view || !view->blocks()) {
        return fail(error, SGPK_ARCHIVE_CONTENT_NOT_REQUESTED, "SGPK 未请求 Blocks");
    }
    auto const& liquids = archive->liquids[index];
    *out = liquids.empty() ? nullptr : liquids.data();
    *count = liquids.size();
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_block_entities(const sgpk_archive* archive, size_t index,
                                        const sgpk_block_entity_view** out, size_t* count,
                                        sgpk_error* error) {
    clearError(error);
    if (archive == nullptr || out == nullptr || count == nullptr || index >= archive->blockEntities.size()) {
        return fail(error, SGPK_ARCHIVE_NOT_FOUND, "SGPK 结构下标越界");
    }
    auto view = archive->archive.structure(index);
    if (!view || !view->blockEntities()) {
        return fail(error, SGPK_ARCHIVE_CONTENT_NOT_REQUESTED, "SGPK 未请求 BlockEntities");
    }
    auto const& entities = archive->blockEntities[index];
    *out = entities.empty() ? nullptr : entities.data();
    *count = entities.size();
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_containers(const sgpk_archive* archive, size_t index,
                                    const sgpk_container_view** out, size_t* count,
                                    sgpk_error* error) {
    clearError(error);
    if (archive == nullptr || out == nullptr || count == nullptr || index >= archive->containers.size()) {
        return fail(error, SGPK_ARCHIVE_NOT_FOUND, "SGPK 结构下标越界");
    }
    auto view = archive->archive.structure(index);
    if (!view || !view->containers()) {
        return fail(error, SGPK_ARCHIVE_CONTENT_NOT_REQUESTED, "SGPK 未请求 Items");
    }
    auto const& containers = archive->containers[index];
    *out = containers.empty() ? nullptr : containers.data();
    *count = containers.size();
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_decode_grid(const sgpk_archive* archive, size_t index,
                                     int32_t* out_grid, size_t cell_count, sgpk_error* error) {
    clearError(error);
    if (archive == nullptr || out_grid == nullptr || index >= archive->infos.size()) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 解码参数非法");
    }
    auto view = archive->archive.structure(index);
    auto blocks = view ? view->blocks() : std::nullopt;
    if (!blocks) return fail(error, SGPK_ARCHIVE_CONTENT_NOT_REQUESTED, "SGPK 未请求 Blocks");
    auto decoded = blocks->decode();
    if (!decoded.ok()) {
        setError(error, decoded.error());
        return statusOf(decoded.error().code);
    }
    auto const cells = decoded.value().cells();
    if (cell_count != cells.size()) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 输出网格长度不符");
    }
    std::memcpy(out_grid, cells.data(), cells.size() * sizeof(int32_t));
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_visit_chunks(const sgpk_archive* archive, size_t index,
                                      sgpk_chunk_fn visitor, void* user, sgpk_error* error) {
    clearError(error);
    if (archive == nullptr || visitor == nullptr || index >= archive->infos.size()) {
        return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK 访问参数非法");
    }
    auto view = archive->archive.structure(index);
    auto blocks = view ? view->blocks() : std::nullopt;
    if (!blocks) return fail(error, SGPK_ARCHIVE_CONTENT_NOT_REQUESTED, "SGPK 未请求 Blocks");
    auto result = blocks->visitChunks([&](ChunkView const& chunk) {
        sgpk_chunk_view target{{chunk.origin[0], chunk.origin[1], chunk.origin[2]},
                               {chunk.size[0], chunk.size[1], chunk.size[2]},
                               chunk.cells.data(), chunk.cells.size()};
        return visitor(&target, user) == 0;
    });
    if (!result.ok()) {
        setError(error, result.error());
        return statusOf(result.error().code);
    }
    return SGPK_ARCHIVE_OK;
}

sgpk_status sgpk_archive_verify(const sgpk_archive* archive, sgpk_error* error) {
    clearError(error);
    if (archive == nullptr) return fail(error, SGPK_ARCHIVE_INVALID_ARGUMENT, "SGPK archive 为空");
    auto result = archive->archive.verify();
    if (!result.ok()) {
        setError(error, result.error());
        return statusOf(result.error().code);
    }
    return SGPK_ARCHIVE_OK;
}

} // extern "C"
