#include "sgpk/SgpkFormat.h"

#include "sgpk/SgpkWriter.h"

#include <cstddef>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace sgpk {
namespace {

FormatError writeOne(ArchiveWriter& writer, StructureInput const& source,
                     FormatError& result) {
    std::vector<std::vector<StateView>> stateArrays(source.palette.size());
    for (std::size_t p = 0; p < source.palette.size(); ++p) {
        stateArrays[p].reserve(source.palette[p].states.size());
        for (auto const& state : source.palette[p].states) {
            stateArrays[p].push_back(StateView{state.key, state.value, state.type});
        }
    }
    std::vector<PaletteView> palette;
    palette.reserve(source.palette.size());
    for (std::size_t p = 0; p < source.palette.size(); ++p) {
        palette.push_back(PaletteView{source.palette[p].name, stateArrays[p]});
    }
    std::vector<BlockEntityView> entities;
    entities.reserve(source.blockEntities.size());
    for (auto const& entity : source.blockEntities) {
        entities.push_back(BlockEntityView{entity.cell, entity.nbt});
    }
    std::vector<std::vector<ItemView>> itemArrays(source.containers.size());
    std::vector<ContainerView> containers;
    containers.reserve(source.containers.size());
    for (std::size_t c = 0; c < source.containers.size(); ++c) {
        auto const& origin = source.containers[c];
        for (auto const& item : origin.items) {
            itemArrays[c].push_back(
                ItemView{item.slot, item.id, item.count, item.damage, item.data});
        }
        containers.push_back(ContainerView{origin.cell, itemArrays[c]});
    }
    StructureDescView desc;
    desc.name = source.name;
    for (int axis = 0; axis < 3; ++axis) {
        desc.min[axis] = source.min[axis];
        desc.size[axis] = source.size[axis];
    }
    desc.palette = palette;
    desc.edition = source.edition;
    desc.editionVersion = source.editionVersion;
    desc.sourcePack = source.sourcePack;
    StructureInputView input{desc, source.grid, source.liquids, entities, containers};
    auto written = writer.writeStructure(input, Encoding::Smallest);
    if (!written.ok()) {
        result.message = written.error().message;
        return result;
    }
    return result;
}

} // namespace

FormatError writeSgpk(std::filesystem::path const& path,
                      std::span<StructureInput const> structures,
                      WriteOptions const& options, std::size_t* outBytes) {
    FormatError result;
    if (structures.empty()) {
        result.message = "没有可写的结构";
        return result;
    }
    ArchiveWriteOptions archiveOptions;
    archiveOptions.compression = Compression::Size;
    archiveOptions.packTarget = options.packTarget;
    archiveOptions.content = static_cast<Content>(
        static_cast<std::uint32_t>(options.mask) | static_cast<std::uint32_t>(ContentMask::Blocks));
    auto writer = ArchiveWriter::create(path, archiveOptions);
    if (!writer.ok()) {
        result.message = writer.error().message;
        return result;
    }
    for (auto const& structure : structures) {
        auto error = writeOne(writer.value(), structure, result);
        if (!error.ok()) return error;
    }
    auto finished = writer.value().finish();
    if (!finished.ok()) {
        result.message = finished.error().message;
        return result;
    }
    if (outBytes != nullptr) *outBytes = writer.value().bytes();
    return result;
}

} // namespace sgpk
