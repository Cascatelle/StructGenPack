#include "SgpkWriterInternal.h"

#include "sgpk/SgpkChunk.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace sgpk {
namespace {

void appendString(std::vector<std::uint8_t>& out, std::string_view text) {
    detail::putU16(out, static_cast<std::uint16_t>(text.size()));
    out.insert(out.end(), reinterpret_cast<std::uint8_t const*>(text.data()),
               reinterpret_cast<std::uint8_t const*>(text.data()) + text.size());
}

Result<WriterStructureOut> makeChunkedOut(StructureDescView const& desc) {
    WriterStructureOut out;
    out.name.assign(desc.name);
    for (int axis = 0; axis < 3; ++axis) {
        out.min[axis] = desc.min[axis];
        out.size[axis] = desc.size[axis];
        out.gridMin[axis] = desc.min[axis];
    }
    out.paletteCount = static_cast<std::uint32_t>(desc.palette.size());
    WriterChunkLayout layout;
    if (!makeChunkLayout(out, layout)) {
        return makeError(ErrorCode::InvalidArgument, "结构区块网格溢出");
    }
    out.chunks.resize(layout.bits);
    out.bitmap.assign((layout.bits + 7) / 8, 0);
    return out;
}

} // namespace

Result<ArchiveWriter> ArchiveWriter::create(std::filesystem::path const& path,
                                            ArchiveWriteOptions options) {
    if (options.packTarget == 0) {
        return makeError(ErrorCode::InvalidArgument, "packTarget 不能为 0");
    }
    if (!hasContent(options.content, Content::Blocks)) {
        return makeError(ErrorCode::InvalidArgument, "写入必须包含 Blocks");
    }
    auto state = std::make_shared<WriterState>(path, options);
    auto opened = state->body.open();
    if (!opened.ok()) return opened.error();
    return ArchiveWriter(std::move(state));
}

ArchiveWriter::ArchiveWriter(std::shared_ptr<WriterState> state) noexcept
    : mState(std::move(state)) {}

Result<StructureSink> ArchiveWriter::beginChunkedStructure(StructureDescView const& desc) {
    if (!mState || mState->failed) {
        return makeError(ErrorCode::Io, mState ? mState->failure : "writer 为空");
    }
    if (mState->openSink != static_cast<std::size_t>(-1)) {
        return makeError(ErrorCode::InvalidArgument, "已有未提交的区块写入器");
    }
    std::uint64_t volume = 0;
    std::uint32_t paletteStates = 0;
    auto valid = validateDesc(desc, volume, paletteStates);
    if (!valid.ok()) return valid.error();
    (void)volume;
    (void)paletteStates;
    auto out = makeChunkedOut(desc);
    if (!out.ok()) return out.error();
    mState->structures.push_back(std::move(out).value());
    auto const index = mState->structures.size() - 1;
    auto palette = writePalette(*mState, desc);
    if (!palette.ok()) return palette.error();
    auto edition = writeEdition(*mState, desc, index);
    if (!edition.ok()) return edition.error();
    mState->openSink = index;
    return StructureSink(mState, index);
}

Result<void> ArchiveWriter::finish() {
    if (!mState) return makeError(ErrorCode::InvalidArgument, "writer 为空");
    return finishWriter(*mState);
}

std::size_t ArchiveWriter::bytes() const noexcept {
    return mState ? static_cast<std::size_t>(mState->bytesWritten) : 0;
}

StructureSink::StructureSink(std::shared_ptr<WriterState> state, std::size_t structureIndex)
    : mState(std::move(state)), mIndex(structureIndex), mActive(true) {}

StructureSink::StructureSink(StructureSink&& other) noexcept
    : mState(std::move(other.mState)),
      mIndex(other.mIndex),
      mActive(other.mActive),
      mLiquidsSet(other.mLiquidsSet),
      mEntitiesSet(other.mEntitiesSet),
      mContainersSet(other.mContainersSet),
      mLiquidCount(other.mLiquidCount),
      mEntityCount(other.mEntityCount),
      mContainerCount(other.mContainerCount),
      mLiquidBytes(std::move(other.mLiquidBytes)),
      mEntityBytes(std::move(other.mEntityBytes)),
      mContainerBytes(std::move(other.mContainerBytes)) {
    other.mActive = false;
}

StructureSink& StructureSink::operator=(StructureSink&& other) noexcept {
    if (this == &other) return *this;
    abandon();
    mState = std::move(other.mState);
    mIndex = other.mIndex;
    mActive = other.mActive;
    mLiquidsSet = other.mLiquidsSet;
    mEntitiesSet = other.mEntitiesSet;
    mContainersSet = other.mContainersSet;
    mLiquidCount = other.mLiquidCount;
    mEntityCount = other.mEntityCount;
    mContainerCount = other.mContainerCount;
    mLiquidBytes = std::move(other.mLiquidBytes);
    mEntityBytes = std::move(other.mEntityBytes);
    mContainerBytes = std::move(other.mContainerBytes);
    other.mActive = false;
    return *this;
}

StructureSink::~StructureSink() { abandon(); }

void StructureSink::abandon() noexcept {
    if (mActive && mState) {
        if (mState->openSink == mIndex) mState->openSink = static_cast<std::size_t>(-1);
        if (!mState->failed) {
            mState->failed = true;
            mState->failure = "区块写入器未提交";
        }
    }
    mActive = false;
}

Result<void> StructureSink::writeChunk(BlockChunkView const& chunk) {
    if (!mActive || !mState) return makeError(ErrorCode::InvalidArgument, "区块写入器无效");
    if (mState->failed) return makeError(ErrorCode::Io, mState->failure);
    if (mIndex >= mState->structures.size()) return makeError(ErrorCode::NotFound, "结构不存在");
    auto& out = mState->structures[mIndex];
    if (out.committed) return makeError(ErrorCode::InvalidArgument, "结构已经提交");
    for (int axis = 0; axis < 3; ++axis) {
        if (chunk.size[axis] == 0 || chunk.size[axis] > kChunkSize || chunk.origin[axis] < 0
            || chunk.origin[axis] > out.size[axis] - chunk.size[axis]) {
            return makeError(ErrorCode::InvalidArgument, "区块 origin/size 越界");
        }
    }
    auto const expected = static_cast<std::size_t>(chunk.size[0]) * chunk.size[1] * chunk.size[2];
    if (chunk.cells.size() != expected) {
        return makeError(ErrorCode::InvalidArgument, "区块 cells 长度与尺寸不符");
    }
    WriterChunkLayout layout;
    if (!makeChunkLayout(out, layout)) {
        (void)mState->fail(makeError(ErrorCode::InvalidArgument, "结构区块网格溢出"));
        return makeError(ErrorCode::InvalidArgument, "结构区块网格溢出");
    }
    std::int32_t cx = floorDiv16(out.min[0] + chunk.origin[0]);
    std::int32_t cy = floorDiv16(out.min[1] + chunk.origin[1]);
    std::int32_t cz = floorDiv16(out.min[2] + chunk.origin[2]);
    std::int32_t cropOrigin[3]{};
    std::uint8_t cropSize[3]{};
    if (!chunkCrop(out, cx, cy, cz, cropOrigin, cropSize)) {
        return makeError(ErrorCode::InvalidArgument, "区块裁剪范围非法");
    }
    for (int axis = 0; axis < 3; ++axis) {
        if (cropOrigin[axis] != chunk.origin[axis] || cropSize[axis] != chunk.size[axis]) {
            return makeError(ErrorCode::InvalidArgument, "区块 origin/size 与裁剪范围不符");
        }
    }
    if (cx < layout.cx0 || cy < layout.cy0 || cz < layout.cz0
        || cx >= layout.cx0 + layout.gx || cy >= layout.cy0 + layout.gy
        || cz >= layout.cz0 + layout.gz) {
        return makeError(ErrorCode::InvalidArgument, "区块坐标超出结构");
    }
    auto const bit = (static_cast<std::size_t>(cy - layout.cy0) * layout.gz
                      + static_cast<std::size_t>(cz - layout.cz0)) * layout.gx
                   + static_cast<std::size_t>(cx - layout.cx0);
    if (bit >= out.chunks.size()) return makeError(ErrorCode::InvalidArgument, "区块网格溢出");
    if ((out.bitmap[bit >> 3] & (1u << (bit & 7))) != 0) {
        return makeError(ErrorCode::InvalidArgument, "区块重复写入");
    }
    std::vector<std::uint32_t> ids(expected, 0);
    std::uint64_t nonDefault = 0;
    for (std::size_t i = 0; i < expected; ++i) {
        auto const value = chunk.cells[i];
        if (value < -1
            || (value >= 0 && static_cast<std::uint32_t>(value) >= out.paletteCount)) {
            return makeError(ErrorCode::InvalidArgument, "区块调色板下标越界");
        }
        if (value >= 0) {
            ++nonDefault;
            ids[i] = static_cast<std::uint32_t>(value);
        }
    }
    std::vector<std::uint8_t> body =
        detail::encodeChunk(ids, chunk.size[0], chunk.size[1], chunk.size[2], out.paletteCount);
    auto ref = mState->emitBody(body);
    if (!ref.ok()) return ref.error();
    ref.value().cx = cx;
    ref.value().cy = cy;
    ref.value().cz = cz;
    out.chunks[bit] = ref.value();
    out.bitmap[bit >> 3] |= static_cast<std::uint8_t>(1u << (bit & 7));
    ++out.chunkCount;
    out.nonDefault += nonDefault;
    return {};
}

Result<void> StructureSink::writeChunk(ChunkView const& chunk) {
    std::vector<std::int32_t> cells(chunk.cells.size());
    for (std::size_t i = 0; i < chunk.cells.size(); ++i) {
        if (chunk.cells[i] > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) {
            return makeError(ErrorCode::InvalidArgument, "区块调色板下标超出 int32");
        }
        cells[i] = chunk.cells[i] == 0 ? -1 : static_cast<std::int32_t>(chunk.cells[i]);
    }
    BlockChunkView view;
    for (int axis = 0; axis < 3; ++axis) {
        view.origin[axis] = chunk.origin[axis];
        view.size[axis] = chunk.size[axis];
    }
    view.cells = cells;
    return writeChunk(view);
}

Result<void> StructureSink::writeLiquids(std::span<LiquidEntry const> liquids) {
    if (!mActive || !mState) return makeError(ErrorCode::InvalidArgument, "区块写入器无效");
    if (mLiquidsSet) return makeError(ErrorCode::InvalidArgument, "liquid 已经写入");
    auto const& out = mState->structures[mIndex];
    std::uint64_t volume = 1;
    for (int axis = 0; axis < 3; ++axis) {
        volume *= static_cast<std::uint64_t>(out.size[axis]);
    }
    for (auto const& liquid : liquids) {
        if (liquid.cell >= volume || liquid.paletteId >= out.paletteCount) {
            return makeError(ErrorCode::InvalidArgument, "附加层条目越界");
        }
    }
    mLiquidBytes.reserve(liquids.size() * 4);
    for (auto const& liquid : liquids) {
        detail::putVarint(mLiquidBytes, liquid.cell);
        detail::putVarint(mLiquidBytes, liquid.paletteId);
    }
    mLiquidCount = static_cast<std::uint32_t>(liquids.size());
    mLiquidsSet = true;
    return {};
}

Result<void> StructureSink::writeBlockEntities(std::span<BlockEntityView const> entities) {
    if (!mActive || !mState) return makeError(ErrorCode::InvalidArgument, "区块写入器无效");
    if (mEntitiesSet) return makeError(ErrorCode::InvalidArgument, "blockEntities 已经写入");
    auto const& out = mState->structures[mIndex];
    std::uint64_t volume = 1;
    for (int axis = 0; axis < 3; ++axis) volume *= static_cast<std::uint64_t>(out.size[axis]);
    for (auto const& entity : entities) {
        if (entity.cell >= volume) return makeError(ErrorCode::InvalidArgument, "方块实体条目越界");
    }
    for (auto const& entity : entities) {
        detail::putVarint(mEntityBytes, entity.cell);
        detail::putVarint(mEntityBytes, entity.nbt.size());
        mEntityBytes.insert(mEntityBytes.end(), entity.nbt.begin(), entity.nbt.end());
    }
    mEntityCount = static_cast<std::uint32_t>(entities.size());
    mEntitiesSet = true;
    return {};
}

Result<void> StructureSink::writeContainers(std::span<ContainerView const> containers) {
    if (!mActive || !mState) return makeError(ErrorCode::InvalidArgument, "区块写入器无效");
    if (mContainersSet) return makeError(ErrorCode::InvalidArgument, "containers 已经写入");
    auto const& out = mState->structures[mIndex];
    std::uint64_t volume = 1;
    for (int axis = 0; axis < 3; ++axis) volume *= static_cast<std::uint64_t>(out.size[axis]);
    for (auto const& container : containers) {
        if (container.cell >= volume) return makeError(ErrorCode::InvalidArgument, "容器条目越界");
        for (auto const& item : container.items) {
            if (item.id.size() > 65535) {
                return makeError(ErrorCode::InvalidArgument, "物品 id 超过 65535 字节");
            }
        }
    }
    for (auto const& container : containers) {
        detail::putVarint(mContainerBytes, container.cell);
        detail::putU32(mContainerBytes, static_cast<std::uint32_t>(container.items.size()));
        for (auto const& item : container.items) {
            detail::putVarint(mContainerBytes, item.slot);
            appendString(mContainerBytes, item.id);
            detail::putU16(mContainerBytes, item.count);
            detail::putU16(mContainerBytes, item.damage);
            detail::putVarint(mContainerBytes, item.data.size());
            mContainerBytes.insert(mContainerBytes.end(), item.data.begin(), item.data.end());
        }
    }
    mContainerCount = static_cast<std::uint32_t>(containers.size());
    mContainersSet = true;
    return {};
}

Result<void> StructureSink::commit() {
    if (!mActive || !mState) return makeError(ErrorCode::InvalidArgument, "区块写入器无效");
    if (mState->failed) return makeError(ErrorCode::Io, mState->failure);
    auto& out = mState->structures[mIndex];
    WriterChunkLayout layout;
    if (!makeChunkLayout(out, layout) || out.chunkCount != layout.bits) {
        return makeError(ErrorCode::InvalidArgument, "结构区块未写完整");
    }
    auto result = finalizeSink(*mState, mIndex, mLiquidBytes, mEntityBytes, mContainerBytes,
                               mLiquidCount, mEntityCount, mContainerCount);
    if (!result.ok()) return result;
    mState->openSink = static_cast<std::size_t>(-1);
    mActive = false;
    return {};
}

} // namespace sgpk
