#include "SgpkWriterInternal.h"

#include "sgpk/SgpkDetail.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace sgpk {
namespace {

Result<void> finishIfStarted(DeflateSection& section) {
    if (!section.started()) return {};
    return section.finish();
}

Result<void> copyRange(std::ifstream& input, std::ofstream& output, std::uint64_t offset,
                       std::uint64_t size) {
    input.clear();
    input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!input) return makeError(ErrorCode::Io, "无法定位 SGPK 临时正文");
    std::vector<std::uint8_t> buffer(64 * 1024);
    std::uint64_t copied = 0;
    while (copied < size) {
        auto const want = static_cast<std::size_t>(
            std::min<std::uint64_t>(buffer.size(), size - copied));
        input.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(want));
        if (static_cast<std::size_t>(input.gcount()) != want) {
            return makeError(ErrorCode::Io, "SGPK 临时正文读取失败");
        }
        output.write(reinterpret_cast<char const*>(buffer.data()),
                     static_cast<std::streamsize>(want));
        if (!output) return makeError(ErrorCode::Io, "SGPK 最终文件写入失败");
        copied += want;
    }
    return {};
}

std::vector<std::uint8_t> buildManifest(WriterState const& state) {
    std::vector<std::uint8_t> manifest;
    detail::putU16(manifest, kVersionMajor);
    detail::putU16(manifest, kVersionMinor);
    detail::putU16(manifest, static_cast<std::uint16_t>(state.structures.size()));
    for (auto const& out : state.structures) {
        detail::putString(manifest, out.name);
        for (int axis = 0; axis < 3; ++axis) detail::putI32(manifest, out.min[axis]);
        for (int axis = 0; axis < 3; ++axis) detail::putI32(manifest, out.size[axis]);
        detail::putU64(manifest, out.nonDefault);
        detail::putU8(manifest, out.flags);
        detail::putU32(manifest, static_cast<std::uint32_t>(out.chunkCount));
        if ((out.flags & 1) != 0) {
            detail::putVarint(manifest, out.flat.packId);
            detail::putVarint(manifest, out.flat.offset);
            continue;
        }
        manifest.insert(manifest.end(), out.bitmap.begin(), out.bitmap.end());
        std::uint32_t previousPack = 0;
        std::uint32_t previousOffset = 0;
        for (std::size_t bit = 0; bit < out.chunks.size(); ++bit) {
            if (((out.bitmap[bit >> 3] >> (bit & 7)) & 1) == 0) continue;
            auto const& ref = out.chunks[bit];
            if (ref.packId == previousPack) {
                detail::putVarint(manifest, 0);
                detail::putVarint(manifest, ref.offset - previousOffset);
            } else {
                detail::putVarint(manifest, ref.packId - previousPack);
                detail::putVarint(manifest, ref.offset);
            }
            previousPack = ref.packId;
            previousOffset = ref.offset;
        }
    }
    return manifest;
}

std::vector<std::uint8_t> buildHeader(std::uint64_t fileSize, std::uint32_t sectionCount,
                                      std::uint64_t manifestOffset, std::uint64_t manifestSize) {
    std::vector<std::uint8_t> header;
    header.reserve(kHeaderSize);
    header.insert(header.end(), kMagic, kMagic + 4);
    detail::putU16(header, kVersionMajor);
    detail::putU16(header, kVersionMinor);
    detail::putU32(header, static_cast<std::uint32_t>(kHeaderSize));
    detail::putU32(header, 0);
    detail::putU64(header, fileSize);
    detail::putU32(header, sectionCount);
    detail::putU32(header, 0);
    detail::putU64(header, manifestOffset);
    detail::putU64(header, manifestSize);
    detail::putU32(header, 0);
    detail::putU32(header, 0);
    detail::putU64(header, 0);
    auto const crc = detail::crc32(header.data(), 60);
    for (int i = 0; i < 4; ++i) header[48 + i] = static_cast<std::uint8_t>((crc >> (8 * i)) & 0xFF);
    return header;
}

std::vector<std::uint8_t> buildTable(std::vector<WriterSectionRecord> const& records,
                                     std::vector<std::uint64_t> const& offsets) {
    std::vector<std::uint8_t> table;
    table.reserve(records.size() * kSectionEntrySize);
    for (std::size_t i = 0; i < records.size(); ++i) {
        auto const& record = records[i];
        detail::putU32(table, static_cast<std::uint32_t>(record.type));
        detail::putU32(table, 0);
        detail::putU64(table, offsets[i]);
        detail::putU64(table, record.stored);
        detail::putU64(table, record.raw);
        detail::putU32(table, record.crc);
        detail::putU32(table, 0);
    }
    return table;
}

} // namespace

Result<void> finishWriter(WriterState& state) {
    if (state.failed) return makeError(ErrorCode::Io, state.failure);
    if (state.finished) return makeError(ErrorCode::InvalidArgument, "writer 已经 finish");
    if (state.openSink != static_cast<std::size_t>(-1)) {
        return makeError(ErrorCode::InvalidArgument, "仍有未提交的区块写入器");
    }
    if (state.structures.empty()) {
        return makeError(ErrorCode::InvalidArgument, "没有要写入的结构");
    }
    if (state.structures.size() > 65535) {
        return makeError(ErrorCode::InvalidArgument, "结构数量超过 65535");
    }
    for (auto const& structure : state.structures) {
        if (!structure.committed) return makeError(ErrorCode::InvalidArgument, "结构尚未提交");
    }
    auto flushed = state.flushPack();
    if (!flushed.ok()) return state.fail(flushed.error());

    auto paletteFinished = state.paletteSection.finish();
    if (!paletteFinished.ok()) return state.fail(paletteFinished.error());
    auto liquidFinished = finishIfStarted(state.liquidSection);
    if (!liquidFinished.ok()) return state.fail(liquidFinished.error());
    auto entityFinished = finishIfStarted(state.blockEntitySection);
    if (!entityFinished.ok()) return state.fail(entityFinished.error());
    auto editionFinished = finishIfStarted(state.editionSection);
    if (!editionFinished.ok()) return state.fail(editionFinished.error());
    auto itemsFinished = finishIfStarted(state.itemsSection);
    if (!itemsFinished.ok()) return state.fail(itemsFinished.error());
    auto bodyFlushed = state.body.flush();
    if (!bodyFlushed.ok()) return state.fail(bodyFlushed.error());

    auto manifestRaw = buildManifest(state);
    std::vector<std::uint8_t> manifestStored;
    if (!detail::deflateRawLevel(manifestRaw.data(), manifestRaw.size(), manifestStored, state.level)) {
        return state.fail(makeError(ErrorCode::Io, "SGPK manifest 压缩失败"));
    }
    auto manifestRecord = state.body.appendBytes(SectionType::Manifest, manifestStored,
                                                 manifestRaw.size());
    if (!manifestRecord.ok()) return state.fail(manifestRecord.error());
    auto paletteRecord = state.body.appendSection(SectionType::Palette, state.paletteSection);
    if (!paletteRecord.ok()) return state.fail(paletteRecord.error());

    std::vector<WriterSectionRecord> canonical{manifestRecord.value(), paletteRecord.value()};
    if (state.anyLiquid) {
        auto record = state.body.appendSection(SectionType::Liquid, state.liquidSection);
        if (!record.ok()) return state.fail(record.error());
        canonical.push_back(record.value());
    }
    if (state.anyBlockEntity) {
        auto record = state.body.appendSection(SectionType::BlockEntity, state.blockEntitySection);
        if (!record.ok()) return state.fail(record.error());
        canonical.push_back(record.value());
    }
    if (state.anyEdition) {
        auto record = state.body.appendSection(SectionType::Edition, state.editionSection);
        if (!record.ok()) return state.fail(record.error());
        canonical.push_back(record.value());
    }
    if (state.anyItems) {
        auto record = state.body.appendSection(SectionType::Items, state.itemsSection);
        if (!record.ok()) return state.fail(record.error());
        canonical.push_back(record.value());
    }
    canonical.insert(canonical.end(), state.packRecords.begin(), state.packRecords.end());
    auto const bodyFlushedAgain = state.body.flush();
    if (!bodyFlushedAgain.ok()) return state.fail(bodyFlushedAgain.error());

    auto const tableBytes = canonical.size() * kSectionEntrySize;
    std::vector<std::uint8_t> zeros(kHeaderSize + tableBytes, 0);
    auto const finalPath = makeTempPath(state.target, "out");
    std::ofstream output(finalPath, std::ios::binary | std::ios::trunc);
    if (!output) return state.fail(makeError(ErrorCode::Io, "无法创建 SGPK 最终临时文件"));
    output.write(reinterpret_cast<char const*>(zeros.data()),
                 static_cast<std::streamsize>(zeros.size()));
    if (!output) {
        std::error_code ignored;
        std::filesystem::remove(finalPath, ignored);
        return state.fail(makeError(ErrorCode::Io, "无法预留 SGPK 头部与段表"));
    }
    std::ifstream bodyInput(state.body.path(), std::ios::binary);
    std::vector<std::uint64_t> finalOffsets(canonical.size());
    for (std::size_t i = 0; i < canonical.size(); ++i) {
        finalOffsets[i] = i == 0 ? kHeaderSize + tableBytes
                                 : finalOffsets[i - 1] + canonical[i - 1].stored;
        auto copied = copyRange(bodyInput, output, canonical[i].bodyOffset, canonical[i].stored);
        if (!copied.ok()) {
            output.close();
            std::error_code ignored;
            std::filesystem::remove(finalPath, ignored);
            return state.fail(copied.error());
        }
    }
    auto const fileSize = finalOffsets.back() + canonical.back().stored;
    auto const manifestOffset = finalOffsets.front();
    auto const manifestSize = canonical.front().stored;
    auto const header = buildHeader(fileSize, static_cast<std::uint32_t>(canonical.size()),
                                    manifestOffset, manifestSize);
    auto const table = buildTable(canonical, finalOffsets);
    output.seekp(0, std::ios::beg);
    output.write(reinterpret_cast<char const*>(header.data()),
                 static_cast<std::streamsize>(header.size()));
    output.write(reinterpret_cast<char const*>(table.data()),
                 static_cast<std::streamsize>(table.size()));
    output.flush();
    if (!output) {
        output.close();
        std::error_code ignored;
        std::filesystem::remove(finalPath, ignored);
        return state.fail(makeError(ErrorCode::Io, "SGPK 最终文件写入失败"));
    }
    output.close();
    auto replaced = atomicReplace(finalPath, state.target);
    if (!replaced.ok()) {
        std::error_code ignored;
        std::filesystem::remove(finalPath, ignored);
        return state.fail(replaced.error());
    }
    state.bytesWritten = fileSize;
    state.finished = true;
    return {};
}

} // namespace sgpk
