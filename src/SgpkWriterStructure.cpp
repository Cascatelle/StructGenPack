#include "SgpkWriterInternal.h"

#include "sgpk/SgpkChunk.h"
#include "sgpk/SgpkWriterParts.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace sgpk {
namespace {

constexpr std::uint64_t kFlatTryLimit = 2'000'000;

std::vector<std::uint8_t> encodeFlatSpan(std::span<std::int32_t const> grid,
                                         std::size_t paletteCount) {
    std::vector<std::uint8_t> out;
    out.push_back(detail::kModeFlat);
    auto const width = static_cast<std::uint8_t>(
        detail::ceilLog2(paletteCount == 0 ? 1 : paletteCount));
    out.push_back(width);
    std::uint64_t accumulator = 0;
    unsigned bits = 0;
    for (auto const value : grid) {
        auto const id = value < 0 ? 0u : static_cast<std::uint16_t>(value);
        accumulator |= static_cast<std::uint64_t>(id) << bits;
        bits += width;
        while (bits >= 8) {
            out.push_back(static_cast<std::uint8_t>(accumulator & 0xFF));
            accumulator >>= 8;
            bits -= 8;
        }
    }
    if (bits != 0) out.push_back(static_cast<std::uint8_t>(accumulator & 0xFF));
    return out;
}

Result<void> validateGrid(std::span<std::int32_t const> grid, std::uint64_t volume,
                          std::size_t paletteCount, std::uint64_t& nonDefault) {
    if (grid.size() != volume) {
        return makeError(ErrorCode::InvalidArgument, "网格尺寸与结构体积不符");
    }
    nonDefault = 0;
    for (auto const value : grid) {
        if (value < -1 || (value >= 0 && static_cast<std::size_t>(value) >= paletteCount)) {
            return makeError(ErrorCode::InvalidArgument, "网格调色板下标越界");
        }
        if (value >= 0) ++nonDefault;
    }
    return {};
}

std::vector<std::uint32_t> chunkIds(std::span<std::int32_t const> grid,
                                    std::int32_t const size[3], std::int32_t const origin[3],
                                    std::int32_t const chunkSize[3]) {
    std::vector<std::uint32_t> ids(static_cast<std::size_t>(chunkSize[0]) * chunkSize[1]
                                   * chunkSize[2], 0);
    std::size_t cell = 0;
    for (std::int32_t y = 0; y < chunkSize[1]; ++y) {
        auto const wy = origin[1] + y;
        for (std::int32_t z = 0; z < chunkSize[2]; ++z) {
            auto const wz = origin[2] + z;
            for (std::int32_t x = 0; x < chunkSize[0]; ++x) {
                auto const wx = origin[0] + x;
                auto const value = grid[static_cast<std::size_t>(wx) * size[1] * size[2]
                                        + static_cast<std::size_t>(wy) * size[2]
                                        + static_cast<std::size_t>(wz)];
                ids[cell++] = value < 0 ? 0u : static_cast<std::uint32_t>(value);
            }
        }
    }
    return ids;
}

struct ChunkWalk {
    WriterChunkLayout layout;
    std::int32_t      cx0{};
    std::int32_t      cy0{};
    std::int32_t      cz0{};
    std::int32_t      gx{};
    std::int32_t      gy{};
    std::int32_t      gz{};
};

bool makeWalk(WriterStructureOut const& out, ChunkWalk& walk) {
    if (!makeChunkLayout(out, walk.layout)) return false;
    walk.cx0 = walk.layout.cx0;
    walk.cy0 = walk.layout.cy0;
    walk.cz0 = walk.layout.cz0;
    walk.gx = walk.layout.gx;
    walk.gy = walk.layout.gy;
    walk.gz = walk.layout.gz;
    return true;
}

std::size_t chunkBit(ChunkWalk const& walk, std::int32_t cx, std::int32_t cy, std::int32_t cz) {
    return (static_cast<std::size_t>(cy - walk.cy0) * walk.gz
            + static_cast<std::size_t>(cz - walk.cz0)) * walk.gx
         + static_cast<std::size_t>(cx - walk.cx0);
}

Result<void> emitChunkBodies(WriterState& state, WriterStructureOut& out,
                             std::span<std::vector<std::uint8_t>> bodies,
                             ChunkWalk const& walk) {
    out.flags = 0;
    out.chunks.resize(walk.layout.bits);
    out.bitmap.assign((walk.layout.bits + 7) / 8, 0);
    std::size_t bodyIndex = 0;
    for (std::int32_t cy = walk.cy0; cy < walk.cy0 + walk.gy; ++cy) {
        for (std::int32_t cz = walk.cz0; cz < walk.cz0 + walk.gz; ++cz) {
            for (std::int32_t cx = walk.cx0; cx < walk.cx0 + walk.gx; ++cx) {
                auto ref = state.emitBody(bodies[bodyIndex++]);
                if (!ref.ok()) return ref.error();
                ref.value().cx = cx;
                ref.value().cy = cy;
                ref.value().cz = cz;
                auto const bit = chunkBit(walk, cx, cy, cz);
                out.chunks[bit] = ref.value();
                out.bitmap[bit >> 3] |= static_cast<std::uint8_t>(1u << (bit & 7));
            }
        }
    }
    out.chunkCount = bodies.size();
    return {};
}

} // namespace

Result<void> ArchiveWriter::writeStructure(StructureInputView const& input, Encoding encoding) {
    if (!mState) return makeError(ErrorCode::InvalidArgument, "writer 为空");
    if (mState->failed) return makeError(ErrorCode::Io, mState->failure);
    if (mState->openSink != static_cast<std::size_t>(-1)) {
        return makeError(ErrorCode::InvalidArgument, "已有未提交的区块写入器");
    }
    std::uint64_t volume = 0;
    std::uint32_t paletteStates = 0;
    auto valid = validateDesc(input.desc, volume, paletteStates);
    if (!valid.ok()) return valid.error();
    (void)paletteStates;
    if (volume > std::numeric_limits<std::size_t>::max()) {
        return makeError(ErrorCode::InvalidArgument, "结构体积超出实现范围");
    }
    auto extras = validateExtras(volume, static_cast<std::uint32_t>(input.desc.palette.size()),
                                 input.liquids, input.blockEntities, input.containers);
    if (!extras.ok()) return extras.error();
    std::uint64_t nonDefault = 0;
    auto gridValid = validateGrid(input.grid, volume, input.desc.palette.size(), nonDefault);
    if (!gridValid.ok()) return gridValid.error();

    WriterStructureOut out;
    out.name.assign(input.desc.name);
    for (int axis = 0; axis < 3; ++axis) {
        out.min[axis] = input.desc.min[axis];
        out.size[axis] = input.desc.size[axis];
        out.gridMin[axis] = input.desc.min[axis];
    }
    out.paletteCount = static_cast<std::uint32_t>(input.desc.palette.size());
    out.nonDefault = nonDefault;
    ChunkWalk walk;
    if (!makeWalk(out, walk)) return makeError(ErrorCode::InvalidArgument, "结构区块网格溢出");

    auto encoded = [&]() -> Result<void> {
        if (encoding == Encoding::Flat) {
            auto body = encodeFlatSpan(input.grid, input.desc.palette.size());
            auto ref = mState->emitBody(body);
            if (!ref.ok()) return ref.error();
            out.flags = 1;
            out.flat = ref.value();
            out.chunkCount = 0;
            return {};
        }
        if (encoding != Encoding::Smallest) {
            out.flags = 0;
            out.chunks.resize(walk.layout.bits);
            out.bitmap.assign((walk.layout.bits + 7) / 8, 0);
            for (std::int32_t cy = walk.cy0; cy < walk.cy0 + walk.gy; ++cy) {
                for (std::int32_t cz = walk.cz0; cz < walk.cz0 + walk.gz; ++cz) {
                    for (std::int32_t cx = walk.cx0; cx < walk.cx0 + walk.gx; ++cx) {
                        std::int32_t origin[3]{};
                        std::uint8_t dims[3]{};
                        if (!chunkCrop(out, cx, cy, cz, origin, dims)) {
                            return makeError(ErrorCode::InvalidArgument, "区块裁剪范围非法");
                        }
                        std::int32_t const chunkSize[3] = {dims[0], dims[1], dims[2]};
                        auto ids = chunkIds(input.grid, out.size, origin, chunkSize);
                        auto body = detail::encodeChunk(ids, dims[0], dims[1], dims[2], out.paletteCount);
                        auto ref = mState->emitBody(body);
                        if (!ref.ok()) return ref.error();
                        ref.value().cx = cx;
                        ref.value().cy = cy;
                        ref.value().cz = cz;
                        auto const bit = chunkBit(walk, cx, cy, cz);
                        out.chunks[bit] = ref.value();
                        out.bitmap[bit >> 3] |= static_cast<std::uint8_t>(1u << (bit & 7));
                    }
                }
            }
            out.chunkCount = walk.layout.bits;
            return {};
        }

        auto const smallPalette = input.desc.palette.size() <= 1024;
        auto const padded = static_cast<std::uint64_t>(walk.layout.bits) * kChunkCells;
        auto const preferFlatOnly = smallPalette && padded > volume * 2 && volume > kFlatTryLimit;
        std::vector<std::vector<std::uint8_t>> bodies;
        if (!preferFlatOnly) {
            bodies.reserve(walk.layout.bits);
            for (std::int32_t cy = walk.cy0; cy < walk.cy0 + walk.gy; ++cy) {
                for (std::int32_t cz = walk.cz0; cz < walk.cz0 + walk.gz; ++cz) {
                    for (std::int32_t cx = walk.cx0; cx < walk.cx0 + walk.gx; ++cx) {
                        std::int32_t origin[3]{};
                        std::uint8_t dims[3]{};
                        if (!chunkCrop(out, cx, cy, cz, origin, dims)) {
                            return makeError(ErrorCode::InvalidArgument, "区块裁剪范围非法");
                        }
                        std::int32_t const chunkSize[3] = {dims[0], dims[1], dims[2]};
                        auto ids = chunkIds(input.grid, out.size, origin, chunkSize);
                        bodies.push_back(detail::encodeChunk(ids, dims[0], dims[1], dims[2],
                                                             out.paletteCount));
                    }
                }
            }
        }
        bool useFlat = false;
        std::vector<std::uint8_t> flatBody;
        if (preferFlatOnly) {
            flatBody = encodeFlatSpan(input.grid, input.desc.palette.size());
            useFlat = true;
        } else if (smallPalette) {
            auto const chunkCompressed = parts::compressedSize(bodies);
            auto const width = detail::ceilLog2(input.desc.palette.size());
            auto const flatRawEstimate = 2 + (static_cast<std::size_t>(volume) * width + 7) / 8;
            bool const tryFlat = volume <= kFlatTryLimit || flatRawEstimate <= chunkCompressed * 4;
            if (tryFlat) {
                flatBody = encodeFlatSpan(input.grid, input.desc.palette.size());
                useFlat = parts::compressedSize({flatBody}) < chunkCompressed;
            }
        }
        if (useFlat) {
            auto ref = mState->emitBody(flatBody);
            if (!ref.ok()) return ref.error();
            out.flags = 1;
            out.flat = ref.value();
            out.chunkCount = 0;
            return {};
        }
        return emitChunkBodies(*mState, out, bodies, walk);
    }();
    if (!encoded.ok()) return mState->fail(encoded.error());

    mState->structures.push_back(std::move(out));
    auto const index = mState->structures.size() - 1;
    auto written = writePalette(*mState, input.desc);
    if (!written.ok()) return written;
    written = writeEdition(*mState, input.desc, index);
    if (!written.ok()) return written;
    return finalizeStructure(*mState, index, input.liquids, input.blockEntities, input.containers);
}

} // namespace sgpk
