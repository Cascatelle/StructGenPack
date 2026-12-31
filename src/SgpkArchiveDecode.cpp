#include "SgpkArchiveInternal.h"

#include "sgpk/SgpkChunk.h"
#include "sgpk/SgpkDetail.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace sgpk {
namespace {

using detail::Cursor;

Result<void> decodeChunkIds(ArchiveState const& state, ChunkRef const& ref,
                            std::vector<std::uint32_t>& ids, std::uint8_t& dx,
                            std::uint8_t& dy, std::uint8_t& dz) {
    auto pack = state.loadPack(ref.packId);
    if (!pack.ok()) return pack.error();
    auto const& bytes = *pack.value();
    if (ref.offset >= bytes.size()) {
        return makeError(ErrorCode::Corrupt, "SGPK 区块记录越界", ref.offset, 0, SectionType::Pack);
    }
    std::size_t offset = ref.offset;
    if (bytes[offset] == 4) {
        Cursor cursor(bytes.data() + offset + 1, bytes.size() - offset - 1);
        std::uint64_t target = 0;
        if (!cursor.varint(target) || target >= offset) {
            return makeError(ErrorCode::Corrupt, "SGPK 区块记录引用非法", ref.offset, 0,
                             SectionType::Pack);
        }
        offset = static_cast<std::size_t>(target);
    }
    if (!detail::decodeChunkBody(bytes.data() + offset, bytes.size() - offset, ids, dx, dy, dz)) {
        return makeError(ErrorCode::Corrupt, "SGPK 区块记录解码失败", ref.offset, 0,
                         SectionType::Pack);
    }
    return {};
}

Result<std::vector<std::int32_t>> decodeFlat(ArchiveState const& state, StructureRecord const& record,
                                             std::size_t volume) {
    auto pack = state.loadPack(record.flat.packId);
    if (!pack.ok()) return pack.error();
    auto const& bytes = *pack.value();
    if (record.flat.offset >= bytes.size()) {
        return makeError(ErrorCode::Corrupt, "SGPK 整条记录越界", record.flat.offset, 0,
                         SectionType::Pack);
    }
    std::size_t offset = record.flat.offset;
    if (bytes[offset] == 4) {
        Cursor cursor(bytes.data() + offset + 1, bytes.size() - offset - 1);
        std::uint64_t target = 0;
        if (!cursor.varint(target) || target >= offset) {
            return makeError(ErrorCode::Corrupt, "SGPK 整条记录引用非法", record.flat.offset, 0,
                             SectionType::Pack);
        }
        offset = static_cast<std::size_t>(target);
    }
    std::vector<std::int32_t> grid;
    if (!detail::decodeFlatBody(bytes.data() + offset, bytes.size() - offset, volume, grid)) {
        return makeError(ErrorCode::Corrupt, "SGPK 整条记录解码失败", record.flat.offset, 0,
                         SectionType::Pack);
    }
    return grid;
}

bool validVolume(StructureRecord const& record, std::size_t& volume) {
    std::uint64_t computed = 1;
    for (int axis = 0; axis < 3; ++axis) {
        auto const size = static_cast<std::uint64_t>(record.info.size[axis]);
        if (computed > std::numeric_limits<std::uint64_t>::max() / size) return false;
        computed *= size;
    }
    if (computed > std::numeric_limits<std::size_t>::max()) return false;
    volume = static_cast<std::size_t>(computed);
    return true;
}

struct Crop {
    std::int32_t base[3]{};
    std::int32_t start[3]{};
    std::int32_t end[3]{};
};

bool cropOf(StructureRecord const& record, ChunkRef const& ref, Crop& crop) {
    crop.base[0] = ref.cx * kChunkSize - record.gridMin[0];
    crop.base[1] = ref.cy * kChunkSize - record.gridMin[1];
    crop.base[2] = ref.cz * kChunkSize - record.gridMin[2];
    for (int axis = 0; axis < 3; ++axis) {
        crop.start[axis] = std::max<std::int32_t>(0, -crop.base[axis]);
        crop.end[axis] = std::min<std::int32_t>(kChunkSize, record.info.size[axis] - crop.base[axis]);
        if (crop.start[axis] >= crop.end[axis]) return false;
    }
    return true;
}

bool visitFlatChunks(StructureRecord const& record, std::vector<std::int32_t> const& grid,
                     std::function<bool(ChunkView const&)> const& visitor) {
    auto const sx = record.info.size[0];
    auto const sy = record.info.size[1];
    auto const sz = record.info.size[2];
    auto const cx0 = floorDiv16(record.info.min[0]);
    auto const cy0 = floorDiv16(record.info.min[1]);
    auto const cz0 = floorDiv16(record.info.min[2]);
    auto const cx1 = floorDiv16(record.info.min[0] + sx - 1);
    auto const cy1 = floorDiv16(record.info.min[1] + sy - 1);
    auto const cz1 = floorDiv16(record.info.min[2] + sz - 1);
    for (std::int32_t cy = cy0; cy <= cy1; ++cy) {
        for (std::int32_t cz = cz0; cz <= cz1; ++cz) {
            for (std::int32_t cx = cx0; cx <= cx1; ++cx) {
                Crop crop;
                if (!cropOf(record, ChunkRef{cx, cy, cz, 0, 0}, crop)) continue;
                auto const dx = crop.end[0] - crop.start[0];
                auto const dy = crop.end[1] - crop.start[1];
                auto const dz = crop.end[2] - crop.start[2];
                std::vector<std::uint32_t> cells(static_cast<std::size_t>(dx) * dy * dz);
                std::size_t cell = 0;
                for (std::int32_t y = crop.start[1]; y < crop.end[1]; ++y) {
                    auto const wy = crop.base[1] + y;
                    for (std::int32_t z = crop.start[2]; z < crop.end[2]; ++z) {
                        auto const wz = crop.base[2] + z;
                        for (std::int32_t x = crop.start[0]; x < crop.end[0]; ++x) {
                            auto const wx = crop.base[0] + x;
                            auto const value = grid[static_cast<std::size_t>(wx) * sy * sz
                                                    + static_cast<std::size_t>(wy) * sz
                                                    + static_cast<std::size_t>(wz)];
                            cells[cell++] = value < 0 ? 0u : static_cast<std::uint32_t>(value);
                        }
                    }
                }
                ChunkView view;
                for (int axis = 0; axis < 3; ++axis) {
                    view.origin[axis] = crop.base[axis] + crop.start[axis];
                }
                view.size[0] = static_cast<std::uint8_t>(dx);
                view.size[1] = static_cast<std::uint8_t>(dy);
                view.size[2] = static_cast<std::uint8_t>(dz);
                view.cells = cells;
                if (!visitor(view)) return false;
            }
        }
    }
    return true;
}

} // namespace

Result<void> decodeArchive(ArchiveState const& state, std::size_t index,
                           std::vector<std::int32_t>& grid) {
    if (index >= state.structures.size()) {
        return makeError(ErrorCode::NotFound, "结构下标越界", 0, index);
    }
    auto const& record = state.structures[index];
    std::size_t volume = 0;
    if (!validVolume(record, volume)) {
        return makeError(ErrorCode::Corrupt, "结构尺寸溢出", 0, index);
    }
    if ((record.flags & 1) != 0) {
        auto flat = decodeFlat(state, record, volume);
        if (!flat.ok()) return flat.error();
        grid = std::move(flat).value();
        return {};
    }
    grid.assign(volume, -1);
    std::vector<std::uint32_t> ids;
    std::uint8_t dx = 0, dy = 0, dz = 0;
    for (auto const& ref : record.chunks) {
        auto error = decodeChunkIds(state, ref, ids, dx, dy, dz);
        if (!error.ok()) return error;
        Crop crop;
        if (!cropOf(record, ref, crop)
            || crop.end[0] - crop.start[0] != dx
            || crop.end[1] - crop.start[1] != dy
            || crop.end[2] - crop.start[2] != dz) {
            return makeError(ErrorCode::Corrupt, "SGPK 区块裁剪尺寸不符", 0, index, SectionType::Pack);
        }
        std::size_t cell = 0;
        for (std::int32_t y = crop.start[1]; y < crop.end[1]; ++y) {
            auto const wy = crop.base[1] + y;
            for (std::int32_t z = crop.start[2]; z < crop.end[2]; ++z) {
                auto const wz = crop.base[2] + z;
                for (std::int32_t x = crop.start[0]; x < crop.end[0]; ++x) {
                    auto const id = ids[cell++];
                    if (id == 0) continue;
                    auto const wx = crop.base[0] + x;
                    auto const offset = static_cast<std::size_t>(wx) * record.info.size[1]
                                      * record.info.size[2]
                                      + static_cast<std::size_t>(wy) * record.info.size[2]
                                      + static_cast<std::size_t>(wz);
                    grid[offset] = static_cast<std::int32_t>(id);
                }
            }
        }
    }
    return {};
}

Result<void> visitArchiveChunks(ArchiveState const& state, std::size_t index,
                                std::function<bool(ChunkView const&)> const& visitor) {
    if (index >= state.structures.size()) {
        return makeError(ErrorCode::NotFound, "结构下标越界", 0, index);
    }
    auto const& record = state.structures[index];
    std::size_t volume = 0;
    if (!validVolume(record, volume)) {
        return makeError(ErrorCode::Corrupt, "结构尺寸溢出", 0, index);
    }
    if ((record.flags & 1) != 0) {
        auto flat = decodeFlat(state, record, volume);
        if (!flat.ok()) return flat.error();
        visitFlatChunks(record, flat.value(), visitor);
        return {};
    }
    std::vector<std::uint32_t> ids;
    std::uint8_t dx = 0, dy = 0, dz = 0;
    for (auto const& ref : record.chunks) {
        auto error = decodeChunkIds(state, ref, ids, dx, dy, dz);
        if (!error.ok()) return error;
        Crop crop;
        if (!cropOf(record, ref, crop)
            || crop.end[0] - crop.start[0] != dx
            || crop.end[1] - crop.start[1] != dy
            || crop.end[2] - crop.start[2] != dz) {
            return makeError(ErrorCode::Corrupt, "SGPK 区块裁剪尺寸不符", 0, index, SectionType::Pack);
        }
        ChunkView view;
        for (int axis = 0; axis < 3; ++axis) {
            view.origin[axis] = crop.base[axis] + crop.start[axis];
        }
        view.size[0] = dx;
        view.size[1] = dy;
        view.size[2] = dz;
        view.cells = ids;
        if (!visitor(view)) break;
    }
    return {};
}

StructureView::StructureView(std::shared_ptr<ArchiveState> state, std::size_t index) noexcept
    : mState(std::move(state)), mIndex(index) {}

StructureInfoView StructureView::info() const noexcept {
    return mState && mIndex < mState->structures.size() ? mState->structures[mIndex].info
                                                        : StructureInfoView{};
}

Edition StructureView::edition() const noexcept {
    return mState && mIndex < mState->structures.size() ? mState->structures[mIndex].edition
                                                        : Edition::Unknown;
}

std::uint32_t StructureView::editionVersion() const noexcept {
    return mState && mIndex < mState->structures.size() ? mState->structures[mIndex].editionVersion : 0;
}

std::string_view StructureView::sourcePack() const noexcept {
    return mState && mIndex < mState->structures.size()
        ? std::string_view(mState->structures[mIndex].sourcePack)
        : std::string_view{};
}

std::optional<BlockContent> StructureView::blocks() const noexcept {
    if (!mState || mIndex >= mState->structures.size()
        || !hasContent(mState->options.content, Content::Blocks)) {
        return std::nullopt;
    }
    return BlockContent(mState, mIndex);
}

std::optional<std::span<BlockEntityView const>> StructureView::blockEntities() const noexcept {
    if (!mState || mIndex >= mState->structures.size()
        || !hasContent(mState->options.content, Content::BlockEntities)) {
        return std::nullopt;
    }
    auto const& record = mState->structures[mIndex];
    std::span<BlockEntityView const> view;
    if (record.blockEntityCount != 0) {
        view = std::span<BlockEntityView const>(
            mState->blockEntities.data() + record.blockEntityBegin, record.blockEntityCount);
    }
    return view;
}

std::optional<std::span<ContainerView const>> StructureView::containers() const noexcept {
    if (!mState || mIndex >= mState->structures.size()
        || !hasContent(mState->options.content, Content::Items)) {
        return std::nullopt;
    }
    auto const& record = mState->structures[mIndex];
    std::span<ContainerView const> view;
    if (record.containerCount != 0) {
        view = std::span<ContainerView const>(
            mState->containers.data() + record.containerBegin, record.containerCount);
    }
    return view;
}

BlockContent::BlockContent(std::shared_ptr<ArchiveState> state, std::size_t index) noexcept
    : mState(std::move(state)), mIndex(index) {}

std::span<PaletteView const> BlockContent::palette() const noexcept {
    if (!mState || mIndex >= mState->structures.size()) return {};
    auto const& record = mState->structures[mIndex];
    if (record.paletteCount == 0) return {};
    return std::span<PaletteView const>(mState->palettes.data() + record.paletteBegin,
                                        record.paletteCount);
}

std::span<LiquidEntry const> BlockContent::liquids() const noexcept {
    if (!mState || mIndex >= mState->structures.size()) return {};
    auto const& record = mState->structures[mIndex];
    if (record.liquidCount == 0) return {};
    return std::span<LiquidEntry const>(mState->liquids.data() + record.liquidBegin,
                                        record.liquidCount);
}

Result<DecodedGrid> BlockContent::decode() const {
    std::vector<std::int32_t> grid;
    auto error = decodeArchive(*mState, mIndex, grid);
    if (!error.ok()) return error.error();
    return DecodedGrid(mState, mIndex, std::move(grid));
}

Result<void> BlockContent::visitChunksRaw(ChunkVisitor const& visitor) const {
    return visitArchiveChunks(*mState, mIndex, visitor);
}

DecodedGrid::DecodedGrid(std::shared_ptr<ArchiveState> state, std::size_t index,
                         std::vector<std::int32_t> cells)
    : mState(std::move(state)), mIndex(index), mCells(std::move(cells)) {}

} // namespace sgpk
