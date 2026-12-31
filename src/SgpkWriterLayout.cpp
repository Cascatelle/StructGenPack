#include "SgpkWriterInternal.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace sgpk {

bool makeChunkLayout(WriterStructureOut const& out, WriterChunkLayout& layout) {
    layout.cx0 = floorDiv16(out.min[0]);
    layout.cy0 = floorDiv16(out.min[1]);
    layout.cz0 = floorDiv16(out.min[2]);
    auto const cx1 = floorDiv16(out.min[0] + out.size[0] - 1);
    auto const cy1 = floorDiv16(out.min[1] + out.size[1] - 1);
    auto const cz1 = floorDiv16(out.min[2] + out.size[2] - 1);
    if (cx1 < layout.cx0 || cy1 < layout.cy0 || cz1 < layout.cz0) return false;
    layout.gx = cx1 - layout.cx0 + 1;
    layout.gy = cy1 - layout.cy0 + 1;
    layout.gz = cz1 - layout.cz0 + 1;
    auto const bits = static_cast<std::uint64_t>(layout.gx) * static_cast<std::uint64_t>(layout.gy)
                    * static_cast<std::uint64_t>(layout.gz);
    if (bits > std::numeric_limits<std::size_t>::max()) return false;
    layout.bits = static_cast<std::size_t>(bits);
    return true;
}

bool chunkCrop(WriterStructureOut const& out, std::int32_t cx, std::int32_t cy, std::int32_t cz,
               std::int32_t origin[3], std::uint8_t size[3]) {
    std::int32_t const bases[3] = {cx * kChunkSize - out.gridMin[0],
                                   cy * kChunkSize - out.gridMin[1],
                                   cz * kChunkSize - out.gridMin[2]};
    for (int axis = 0; axis < 3; ++axis) {
        auto const start = std::max<std::int32_t>(0, -bases[axis]);
        auto const end = std::min<std::int32_t>(kChunkSize, out.size[axis] - bases[axis]);
        if (start >= end || end - start > 255) return false;
        origin[axis] = bases[axis] + start;
        size[axis] = static_cast<std::uint8_t>(end - start);
    }
    return true;
}

Result<void> validateExtras(std::uint64_t volume, std::uint32_t paletteCount,
                            std::span<LiquidEntry const> liquids,
                            std::span<BlockEntityView const> entities,
                            std::span<ContainerView const> containers) {
    for (auto const& liquid : liquids) {
        if (liquid.cell >= volume || liquid.paletteId >= paletteCount) {
            return makeError(ErrorCode::InvalidArgument, "附加层条目越界");
        }
    }
    for (auto const& entity : entities) {
        if (entity.cell >= volume) {
            return makeError(ErrorCode::InvalidArgument, "方块实体条目越界");
        }
    }
    for (auto const& container : containers) {
        if (container.cell >= volume) {
            return makeError(ErrorCode::InvalidArgument, "容器条目越界");
        }
        for (auto const& item : container.items) {
            if (item.id.size() > 65535) {
                return makeError(ErrorCode::InvalidArgument, "物品 id 超过 65535 字节");
            }
        }
    }
    return {};
}

} // namespace sgpk
