// SGPK C ABI：写入器（直接创建 .sgpk）与整结构一次性读取。
#include "sgpk.h"

#include "sgpk/SgpkFormat.h"

#include <cstring>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace sgm = sgpk;

thread_local std::string gLastLoadError;

struct WriterHandle {
    std::filesystem::path        path;
    std::vector<sgm::StructureInput> structures;
    std::string                  error;
    std::uint64_t                bytes{};
    bool                         finished{};
    sgm::ContentMask             mask{sgm::ContentMask::All};
};

struct StructureOwner {
    std::string                                 name;
    std::vector<sgm::PaletteItem>               palette;
    std::vector<std::vector<sgpk_state>>        stateArrays;
    std::vector<std::int32_t>                   grid;
    std::vector<sgpk_liquid>                    liquids;
    std::vector<sgpk_block_entity>              blockEntities;
    std::vector<std::vector<std::uint8_t>>      nbtBlobs;
};

void setError(std::string& target, char const* message) {
    target = message != nullptr ? message : "SGPK 未知错误";
}

sgpk_palette_item* allocPalette(std::size_t count) {
    return count == 0 ? nullptr : new (std::nothrow) sgpk_palette_item[count]();
}

} // namespace

extern "C" {

sgpk_writer* sgpk_writer_create(const char* path, const char** outError) {
    if (path == nullptr || path[0] == '\0') {
        gLastLoadError = "写入路径为空";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return nullptr;
    }
    auto* handle = new (std::nothrow) WriterHandle();
    if (handle == nullptr) {
        gLastLoadError = "内存不足";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return nullptr;
    }
    handle->path = std::filesystem::path(path);
    if (outError != nullptr) *outError = nullptr;
    return reinterpret_cast<sgpk_writer*>(handle);
}

int sgpk_writer_add(sgpk_writer* writer, const sgpk_structure_input* input, const char** outError) {
    if (outError != nullptr) *outError = nullptr;
    if (writer == nullptr || input == nullptr) {
        gLastLoadError = "writer 或 structure 为空";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }
    auto& handle = *reinterpret_cast<WriterHandle*>(writer);
    if (handle.finished) {
        setError(handle.error, "写入器已经 finish，不能继续添加结构");
        if (outError != nullptr) *outError = handle.error.c_str();
        return 1;
    }
    if (input->size[0] <= 0 || input->size[1] <= 0 || input->size[2] <= 0
        || input->palette_count == 0 || input->palette == nullptr) {
        setError(handle.error, "结构尺寸或调色板非法");
        if (outError != nullptr) *outError = handle.error.c_str();
        return 1;
    }

    sgm::StructureInput structure;
    structure.name = input->name != nullptr ? input->name : "structure";
    for (int axis = 0; axis < 3; ++axis) {
        structure.min[axis]  = input->min[axis];
        structure.size[axis] = input->size[axis];
    }
    auto const volume = static_cast<std::size_t>(input->size[0])
                      * static_cast<std::size_t>(input->size[1])
                      * static_cast<std::size_t>(input->size[2]);

    structure.palette.reserve(input->palette_count);
    for (std::uint32_t p = 0; p < input->palette_count; ++p) {
        auto const& source = input->palette[p];
        sgm::PaletteItem item;
        item.name = source.name != nullptr ? source.name : "";
        item.states.reserve(source.state_count);
        for (std::uint32_t s = 0; s < source.state_count; ++s) {
            auto const& state = source.states[s];
            item.states.push_back(sgm::StateEntry{
                state.key != nullptr ? state.key : "",
                state.value != nullptr ? state.value : "",
                state.type,
            });
        }
        structure.palette.push_back(std::move(item));
    }
    structure.grid.assign(volume, -1);
    if (input->grid != nullptr) {
        std::memcpy(structure.grid.data(), input->grid, volume * sizeof(std::int32_t));
    }
    for (std::uint32_t i = 0; i < input->liquid_count; ++i) {
        structure.liquids.push_back(
            sgm::LiquidEntry{input->liquids[i].cell, input->liquids[i].palette_id});
    }
    for (std::uint32_t i = 0; i < input->block_entity_count; ++i) {
        auto const& source = input->block_entities[i];
        sgm::BlockEntityInput entity;
        entity.cell = source.cell;
        if (source.nbt != nullptr && source.nbt_size > 0) {
            entity.nbt.assign(source.nbt, source.nbt + source.nbt_size);
        }
        structure.blockEntities.push_back(std::move(entity));
    }
    handle.structures.push_back(std::move(structure));
    return 0;
}

int sgpk_writer_add_ex(sgpk_writer* writer, const sgpk_structure_input_ex* input,
                        const char** outError) {
    if (outError != nullptr) *outError = nullptr;
    if (writer == nullptr || input == nullptr) {
        gLastLoadError = "writer 或 structure 为空";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }
    if (input->edition > 2) {
        gLastLoadError = "edition 取值非法";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }
    auto const volume = static_cast<std::uint64_t>(input->size[0])
                      * static_cast<std::uint64_t>(input->size[1])
                      * static_cast<std::uint64_t>(input->size[2]);
    for (std::uint32_t c = 0; c < input->container_count; ++c) {
        auto const& container = input->containers[c];
        if (container.cell >= volume) {
            gLastLoadError = "容器下标越界";
            if (outError != nullptr) *outError = gLastLoadError.c_str();
            return 1;
        }
        for (std::uint32_t i = 0; i < container.item_count; ++i) {
            if (container.items[i].id == nullptr) {
                gLastLoadError = "物品 id 为空";
                if (outError != nullptr) *outError = gLastLoadError.c_str();
                return 1;
            }
            if (container.items[i].data_size > 0 && container.items[i].data == nullptr) {
                gLastLoadError = "物品 data 为空但长度非 0";
                if (outError != nullptr) *outError = gLastLoadError.c_str();
                return 1;
            }
        }
    }

    sgpk_structure_input base{};
    base.name               = input->name;
    base.palette_count      = input->palette_count;
    base.palette            = input->palette;
    base.grid               = input->grid;
    base.liquid_count       = input->liquid_count;
    base.liquids            = input->liquids;
    base.block_entity_count = input->block_entity_count;
    base.block_entities     = input->block_entities;
    for (int axis = 0; axis < 3; ++axis) {
        base.min[axis]  = input->min[axis];
        base.size[axis] = input->size[axis];
    }
    if (sgpk_writer_add(writer, &base, outError) != 0) return 1;

    auto& handle = *reinterpret_cast<WriterHandle*>(writer);
    auto& structure = handle.structures.back();
    structure.edition        = static_cast<sgm::Edition>(input->edition);
    structure.editionVersion = input->edition_version;
    structure.sourcePack = input->source_pack != nullptr ? input->source_pack : "";
    structure.containers.clear();
    structure.containers.reserve(input->container_count);
    for (std::uint32_t c = 0; c < input->container_count; ++c) {
        auto const& source = input->containers[c];
        sgm::Container container;
        container.cell = source.cell;
        container.items.reserve(source.item_count);
        for (std::uint32_t i = 0; i < source.item_count; ++i) {
            auto const& item = source.items[i];
            sgm::ItemData copy;
            copy.slot   = item.slot;
            copy.id     = item.id;
            copy.count  = item.count;
            copy.damage = item.damage;
            if (item.data != nullptr && item.data_size > 0) {
                copy.data.assign(item.data, item.data + item.data_size);
            }
            container.items.push_back(std::move(copy));
        }
        structure.containers.push_back(std::move(container));
    }
    return 0;
}

int sgpk_writer_finish(sgpk_writer* writer, const char** outError) {
    if (outError != nullptr) *outError = nullptr;
    if (writer == nullptr) {
        gLastLoadError = "writer 为空";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }
    auto& handle = *reinterpret_cast<WriterHandle*>(writer);
    if (handle.finished) {
        setError(handle.error, "写入器已经 finish");
        if (outError != nullptr) *outError = handle.error.c_str();
        return 1;
    }
    if (handle.structures.empty()) {
        setError(handle.error, "没有要写入的结构");
        if (outError != nullptr) *outError = handle.error.c_str();
        return 1;
    }
    std::size_t bytes = 0;
    sgm::WriteOptions options;
    options.mask       = handle.mask;
    auto const  error  = sgm::writeSgpk(handle.path, handle.structures, options, &bytes);
    if (!error.ok()) {
        setError(handle.error, error.message.c_str());
        if (outError != nullptr) *outError = handle.error.c_str();
        return 1;
    }
    handle.bytes    = bytes;
    handle.finished = true;
    return 0;
}

void sgpk_writer_set_content_mask(sgpk_writer* writer, uint32_t contentMask) {
    if (writer == nullptr) return;
    auto& handle = *reinterpret_cast<WriterHandle*>(writer);
    handle.mask = static_cast<sgm::ContentMask>(contentMask);
}

void sgpk_writer_destroy(sgpk_writer* writer) {
    delete reinterpret_cast<WriterHandle*>(writer);
}

const char* sgpk_writer_last_error(const sgpk_writer* writer) {
    if (writer == nullptr) return "writer 为空";
    auto const& handle = *reinterpret_cast<WriterHandle const*>(writer);
    return handle.error.empty() ? "" : handle.error.c_str();
}

uint64_t sgpk_writer_bytes(const sgpk_writer* writer) {
    if (writer == nullptr) return 0;
    return reinterpret_cast<WriterHandle const*>(writer)->bytes;
}

int sgpk_load(const char* path, size_t structureIndex, sgpk_structure_data* out,
              const char** outError) {
    if (outError != nullptr) *outError = nullptr;
    if (path == nullptr || out == nullptr) {
        gLastLoadError = "参数为空";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }
    sgm::Reader reader;
    auto const  openError = reader.open(std::filesystem::path(path));
    if (!openError.ok()) {
        gLastLoadError = openError.message;
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }
    if (structureIndex >= reader.structureCount()) {
        gLastLoadError = "结构下标越界";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }

    auto owner = std::make_unique<StructureOwner>();
    auto const info = reader.structure(structureIndex);

    // 调色板
    std::size_t paletteCount = 0;
    while (reader.paletteItem(structureIndex, paletteCount) != nullptr) ++paletteCount;
    owner->palette.reserve(paletteCount);
    for (std::size_t p = 0; p < paletteCount; ++p) {
        auto const* item = reader.paletteItem(structureIndex, p);
        sgm::PaletteItem copy;
        copy.name = item->name;
        copy.states = item->states;
        owner->palette.push_back(std::move(copy));
    }
    std::memset(out, 0, sizeof(*out));
    owner->name = info.name;
    out->info.name = owner->name.c_str();
    out->info.cells = info.cells;
    out->info.chunks = info.chunks;
    for (int axis = 0; axis < 3; ++axis) {
        out->info.min[axis]  = info.min[axis];
        out->info.size[axis] = info.size[axis];
    }

    // 网格
    auto const decodeError = reader.decode(structureIndex, owner->grid);
    if (!decodeError.ok()) {
        gLastLoadError = decodeError.message;
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }

    // 调色板视图（需等 palette 与 states 都稳定后再取指针）
    owner->stateArrays.resize(paletteCount);
    out->palette = allocPalette(paletteCount);
    if (paletteCount > 0 && out->palette == nullptr) {
        gLastLoadError = "内存不足";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }
    for (std::size_t p = 0; p < paletteCount; ++p) {
        auto const& item = owner->palette[p];
        auto& states = owner->stateArrays[p];
        states.reserve(item.states.size());
        for (auto const& state : item.states) {
            states.push_back(sgpk_state{state.key.c_str(), state.value.c_str(), state.type});
        }
        out->palette[p].name        = item.name.c_str();
        out->palette[p].state_count = static_cast<std::uint32_t>(states.size());
        out->palette[p].states      = states.empty() ? nullptr : states.data();
    }

    // 液体
    auto const liquidCount = reader.liquidCount(structureIndex);
    out->liquids = liquidCount == 0 ? nullptr : new (std::nothrow) sgpk_liquid[liquidCount]();
    if (liquidCount > 0 && out->liquids == nullptr) {
        sgpk_free_structure(out);
        gLastLoadError = "内存不足";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }
    for (std::size_t i = 0; i < liquidCount; ++i) {
        auto const entry = reader.liquidAt(structureIndex, i);
        out->liquids[i] = sgpk_liquid{entry.cell, entry.paletteId};
    }

    // 方块实体
    auto const entityCount = reader.blockEntityCount(structureIndex);
    out->block_entities =
        entityCount == 0 ? nullptr : new (std::nothrow) sgpk_block_entity[entityCount]();
    if (entityCount > 0 && out->block_entities == nullptr) {
        sgpk_free_structure(out);
        gLastLoadError = "内存不足";
        if (outError != nullptr) *outError = gLastLoadError.c_str();
        return 1;
    }
    owner->nbtBlobs.reserve(entityCount);
    for (std::size_t i = 0; i < entityCount; ++i) {
        auto const view = reader.blockEntityAt(structureIndex, i);
        std::vector<std::uint8_t> blob(view.nbt.begin(), view.nbt.end());
        owner->nbtBlobs.push_back(std::move(blob));
        auto const& stored = owner->nbtBlobs.back();
        out->block_entities[i].cell     = view.cell;
        out->block_entities[i].nbt      = stored.empty() ? nullptr : stored.data();
        out->block_entities[i].nbt_size = static_cast<std::uint32_t>(stored.size());
    }

    out->palette_count        = static_cast<std::uint32_t>(paletteCount);
    out->grid                 = owner->grid.data();
    out->liquid_count         = static_cast<std::uint32_t>(liquidCount);
    out->block_entity_count   = static_cast<std::uint32_t>(entityCount);
    out->internal             = owner.release();
    return 0;
}

void sgpk_free_structure(sgpk_structure_data* data) {
    if (data == nullptr) return;
    delete[] data->palette;
    delete[] data->liquids;
    delete[] data->block_entities;
    delete reinterpret_cast<StructureOwner*>(data->internal);
    std::memset(data, 0, sizeof(*data));
}

} // extern "C"
