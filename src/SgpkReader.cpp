#include "sgpk/SgpkFormat.h"

#include "sgpk/SgpkArchive.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sgpk {

struct Reader::Impl {
    Archive                                       archive;
    ContentMask                                   contentMask{ContentMask::Blocks};
    std::vector<std::vector<PaletteItem>>          palettes;
    std::vector<std::vector<Container>>            containers;
    std::vector<std::string>                       sourcePacks;

    explicit Impl(Archive value)
        : archive(std::move(value)),
          contentMask(static_cast<ContentMask>(archive.loadedContent())) {}

    bool build() {
        auto const count = archive.structureCount();
        palettes.resize(count);
        containers.resize(count);
        sourcePacks.resize(count);
        for (std::size_t index = 0; index < count; ++index) {
            auto view = archive.structure(index);
            if (!view) return false;
            sourcePacks[index].assign(view->sourcePack());
            auto blocks = view->blocks();
            if (!blocks) return false;
            auto const palette = blocks->palette();
            palettes[index].reserve(palette.size());
            for (auto const& item : palette) {
                PaletteItem legacy;
                legacy.name.assign(item.name);
                legacy.states.reserve(item.states.size());
                for (auto const& state : item.states) {
                    legacy.states.push_back(
                        StateEntry{std::string(state.key), std::string(state.value), state.type});
                }
                palettes[index].push_back(std::move(legacy));
            }
            auto containerViews = view->containers();
            if (containerViews) {
                containers[index].reserve(containerViews->size());
                for (auto const& source : *containerViews) {
                    Container legacy;
                    legacy.cell = source.cell;
                    legacy.items.reserve(source.items.size());
                    for (auto const& item : source.items) {
                        ItemData value;
                        value.slot = item.slot;
                        value.id.assign(item.id);
                        value.count = item.count;
                        value.damage = item.damage;
                        value.data.assign(item.data.begin(), item.data.end());
                        legacy.items.push_back(std::move(value));
                    }
                    containers[index].push_back(std::move(legacy));
                }
            }
        }
        return true;
    }
};

FormatError Reader::open(std::filesystem::path const& path, ReadOptions options) {
    FormatError result;
    mImpl.reset();
    ArchiveReadOptions archiveOptions;
    archiveOptions.content = static_cast<Content>(
        static_cast<std::uint32_t>(options.mask) | static_cast<std::uint32_t>(ContentMask::Blocks));
    archiveOptions.integrity = Integrity::Full;
    auto opened = Archive::open(path, archiveOptions);
    if (!opened.ok()) {
        result.message = opened.error().message;
        return result;
    }
    auto impl = std::make_shared<Impl>(std::move(opened).value());
    if (!impl->build()) {
        result.message = "SGPK 旧接口视图建立失败";
        return result;
    }
    mImpl = std::move(impl);
    return result;
}

FormatError Reader::decode(std::size_t index, std::vector<std::int32_t>& grid) const {
    FormatError result;
    if (!mImpl || index >= mImpl->archive.structureCount()) {
        result.message = "结构下标越界";
        return result;
    }
    auto blocks = mImpl->archive.structure(index)->blocks();
    if (!blocks) {
        result.message = "结构没有方块内容";
        return result;
    }
    auto decoded = blocks->decode();
    if (!decoded.ok()) {
        result.message = decoded.error().message;
        return result;
    }
    grid = std::move(decoded).value().takeCells();
    return result;
}

ContentMask Reader::contentMask() const noexcept {
    return mImpl ? mImpl->contentMask : ContentMask::Blocks;
}

std::size_t Reader::structureCount() const noexcept {
    return mImpl ? mImpl->archive.structureCount() : 0;
}

std::size_t Reader::packCount() const noexcept {
    return mImpl ? mImpl->archive.packCount() : 0;
}

StructureInfo Reader::structure(std::size_t index) const {
    StructureInfo info;
    if (!mImpl || index >= mImpl->archive.structureCount()) return info;
    auto const view = mImpl->archive.structure(index);
    auto const source = view->info();
    info.name.assign(source.name);
    for (int axis = 0; axis < 3; ++axis) {
        info.min[axis] = source.min[axis];
        info.size[axis] = source.size[axis];
    }
    info.cells = source.cells;
    info.chunks = source.chunks;
    return info;
}

PaletteItem const* Reader::paletteItem(std::size_t structureIndex, std::size_t paletteIndex) const {
    if (!mImpl || structureIndex >= mImpl->palettes.size()) return nullptr;
    auto const& palette = mImpl->palettes[structureIndex];
    return paletteIndex < palette.size() ? &palette[paletteIndex] : nullptr;
}

std::size_t Reader::liquidCount(std::size_t structureIndex) const noexcept {
    if (!mImpl || structureIndex >= mImpl->archive.structureCount()) return 0;
    auto blocks = mImpl->archive.structure(structureIndex)->blocks();
    return blocks ? blocks->liquids().size() : 0;
}

LiquidEntry Reader::liquidAt(std::size_t structureIndex, std::size_t index) const noexcept {
    if (!mImpl || structureIndex >= mImpl->archive.structureCount()) return {};
    auto blocks = mImpl->archive.structure(structureIndex)->blocks();
    if (!blocks || index >= blocks->liquids().size()) return {};
    return blocks->liquids()[index];
}

std::size_t Reader::blockEntityCount(std::size_t structureIndex) const noexcept {
    if (!mImpl || structureIndex >= mImpl->archive.structureCount()) return 0;
    auto entities = mImpl->archive.structure(structureIndex)->blockEntities();
    return entities ? entities->size() : 0;
}

BlockEntityView Reader::blockEntityAt(std::size_t structureIndex, std::size_t index) const noexcept {
    if (!mImpl || structureIndex >= mImpl->archive.structureCount()) return {};
    auto entities = mImpl->archive.structure(structureIndex)->blockEntities();
    return entities && index < entities->size() ? (*entities)[index] : BlockEntityView{};
}

Edition Reader::edition(std::size_t structureIndex) const noexcept {
    if (!mImpl || structureIndex >= mImpl->archive.structureCount()) return Edition::Unknown;
    return mImpl->archive.structure(structureIndex)->edition();
}

std::uint32_t Reader::editionVersion(std::size_t structureIndex) const noexcept {
    if (!mImpl || structureIndex >= mImpl->archive.structureCount()) return 0;
    return mImpl->archive.structure(structureIndex)->editionVersion();
}

std::string const& Reader::sourcePack(std::size_t structureIndex) const noexcept {
    static std::string const empty;
    return mImpl && structureIndex < mImpl->sourcePacks.size()
        ? mImpl->sourcePacks[structureIndex] : empty;
}

std::size_t Reader::containerCount(std::size_t structureIndex) const noexcept {
    if (!mImpl || structureIndex >= mImpl->containers.size()) return 0;
    return mImpl->containers[structureIndex].size();
}

Container const* Reader::containerAt(std::size_t structureIndex, std::size_t index) const noexcept {
    if (!mImpl || structureIndex >= mImpl->containers.size()) return nullptr;
    auto const& containers = mImpl->containers[structureIndex];
    return index < containers.size() ? &containers[index] : nullptr;
}

} // namespace sgpk
