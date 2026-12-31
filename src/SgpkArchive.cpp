#include "SgpkArchiveInternal.h"

#include "sgpk/SgpkDetail.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace sgpk {
namespace {

using detail::Cursor;

class MemorySource final : public ArchiveSource {
public:
    explicit MemorySource(std::span<std::uint8_t const> bytes) : mBytes(bytes) {}
    MemorySource(std::vector<std::uint8_t> bytes)
        : mOwned(std::make_shared<std::vector<std::uint8_t>>(std::move(bytes))),
          mBytes(mOwned->data(), mOwned->size()) {}

    std::uint64_t size() const noexcept override { return mBytes.size(); }

    Result<void> readAt(std::uint64_t offset, std::size_t length, std::uint8_t* out) const override {
        if (offset > mBytes.size() || length > mBytes.size() - static_cast<std::size_t>(offset)) {
            return makeError(ErrorCode::Corrupt, "SGPK 读取范围越界", offset);
        }
        std::memcpy(out, mBytes.data() + static_cast<std::size_t>(offset), length);
        return {};
    }

private:
    std::shared_ptr<std::vector<std::uint8_t>> mOwned;
    std::span<std::uint8_t const>              mBytes;
};

class FileSource final : public ArchiveSource {
public:
    explicit FileSource(std::filesystem::path const& path) : mPath(path) {}

    bool open() {
        std::error_code error;
        auto const size = std::filesystem::file_size(mPath, error);
        if (error) return false;
        mSize = size;
        mFile.open(mPath, std::ios::binary);
        return mFile.good();
    }

    std::uint64_t size() const noexcept override { return mSize; }

    Result<void> readAt(std::uint64_t offset, std::size_t length, std::uint8_t* out) const override {
        if (offset > mSize || length > mSize - offset) {
            return makeError(ErrorCode::Corrupt, "SGPK 读取范围越界", offset);
        }
        std::lock_guard<std::mutex> lock(mMutex);
        mFile.clear();
        mFile.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        mFile.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(length));
        if (!mFile || static_cast<std::size_t>(mFile.gcount()) != length) {
            return makeError(ErrorCode::Io, "SGPK 文件读取失败", offset);
        }
        return {};
    }

private:
    std::filesystem::path       mPath;
    mutable std::ifstream       mFile;
    mutable std::mutex          mMutex;
    std::uint64_t               mSize{};
};

SectionEntry const* findSection(ArchiveState const& state, SectionType type) {
    SectionEntry const* found = nullptr;
    for (auto const& section : state.sections) {
        if (section.type == type) found = &section;
    }
    return found;
}

Result<void> decodeSection(ArchiveState const& state, SectionEntry const& entry,
                           std::vector<std::uint8_t>& out) {
    if (entry.stored > std::numeric_limits<std::size_t>::max()
        || entry.raw > std::numeric_limits<std::size_t>::max()
        || entry.stored > std::numeric_limits<std::uint32_t>::max()
        || entry.raw > std::numeric_limits<std::uint32_t>::max()) {
        return makeError(ErrorCode::Corrupt, "SGPK 段尺寸超出实现范围", entry.offset, 0, entry.type);
    }
    std::vector<std::uint8_t> stored(static_cast<std::size_t>(entry.stored));
    auto error = state.source->readAt(entry.offset, stored.size(), stored.data());
    if (!error.ok()) return error;
    if (detail::crc32(stored.data(), stored.size()) != entry.crc) {
        return makeError(ErrorCode::Corrupt, "SGPK 段校验失败（文件损坏）", entry.offset, 0, entry.type);
    }
    if (!detail::inflateRaw(stored.data(), stored.size(), static_cast<std::size_t>(entry.raw), out)) {
        return makeError(ErrorCode::Corrupt, "SGPK 段解压失败", entry.offset, 0, entry.type);
    }
    return {};
}

} // namespace

std::int32_t floorDiv16(std::int32_t value) noexcept {
    return value >= 0 ? value / 16 : -(((-value) + 15) / 16);
}

Error makeError(ErrorCode code, std::string message, std::uint64_t offset,
                std::size_t structure, SectionType section) {
    Error error;
    error.code = code;
    error.message = std::move(message);
    error.fileOffset = offset;
    error.structure = structure;
    error.section = section;
    return error;
}

Result<std::vector<std::uint8_t>> ArchiveState::readSection(SectionEntry const& entry) const {
    std::vector<std::uint8_t> out;
    auto error = decodeSection(*this, entry, out);
    if (!error.ok()) return error.error();
    return out;
}

Result<std::shared_ptr<std::vector<std::uint8_t>>> ArchiveState::loadPack(
    std::uint32_t packId) const {
    if (packId >= packSections.size()) {
        return makeError(ErrorCode::Corrupt, "SGPK pack 下标越界", 0, 0, SectionType::Pack);
    }
    std::lock_guard<std::mutex> lock(cacheMutex);
    auto found = packCache.find(packId);
    if (found != packCache.end()) {
        found->second.stamp = ++cacheClock;
        return found->second.data;
    }
    auto decoded = readSection(sections[packSections[packId]]);
    if (!decoded.ok()) return decoded.error();
    auto data = std::make_shared<std::vector<std::uint8_t>>(std::move(decoded).value());
    auto const size = data->size();
    if (options.packCacheBytes == 0 || size > options.packCacheBytes) return data;
    while (!packCache.empty() && cacheBytes + size > options.packCacheBytes) {
        auto oldest = packCache.end();
        for (auto it = packCache.begin(); it != packCache.end(); ++it) {
            if (oldest == packCache.end() || it->second.stamp < oldest->second.stamp) oldest = it;
        }
        cacheBytes -= oldest->second.data->size();
        packCache.erase(oldest);
    }
    packCache.emplace(packId, PackCacheEntry{data, ++cacheClock});
    cacheBytes += size;
    return data;
}

namespace {

Result<std::shared_ptr<ArchiveState>> openState(std::shared_ptr<ArchiveSource> source,
                                                ArchiveReadOptions const& options) {
    if (!source || source->size() < kHeaderSize) {
        return makeError(ErrorCode::Corrupt, "SGPK 头部不完整");
    }
    std::array<std::uint8_t, kHeaderSize> header{};
    auto error = source->readAt(0, header.size(), header.data());
    if (!error.ok()) return error.error();
    Cursor cursor(header.data(), header.size());
    std::uint8_t magic[4]{};
    std::uint16_t major = 0, minor = 0;
    std::uint32_t headerSize = 0, flags = 0, sectionCount = 0, headerCrc = 0, reserved = 0;
    std::uint64_t fileSize = 0, manifestOffset = 0, manifestSize = 0, reserved2 = 0;
    for (auto& byte : magic) {
        if (!cursor.u8(byte)) return makeError(ErrorCode::Corrupt, "SGPK 头部损坏");
    }
    if (magic[0] != kMagic[0] || magic[1] != kMagic[1] || magic[2] != kMagic[2] || magic[3] != kMagic[3]) {
        return makeError(ErrorCode::Corrupt, "不是 SGPK 文件");
    }
    if (!cursor.u16(major) || !cursor.u16(minor) || !cursor.u32(headerSize) || !cursor.u32(flags)
        || !cursor.u64(fileSize) || !cursor.u32(sectionCount) || !cursor.u32(reserved)
        || !cursor.u64(manifestOffset) || !cursor.u64(manifestSize) || !cursor.u32(headerCrc)
        || !cursor.u32(reserved) || !cursor.u64(reserved2)) {
        return makeError(ErrorCode::Corrupt, "SGPK 头部字段损坏");
    }
    (void)minor;
    (void)flags;
    (void)manifestOffset;
    (void)manifestSize;
    (void)reserved2;
    if (major != kVersionMajor) return makeError(ErrorCode::UnsupportedVersion, "不支持的 SGPK 主版本");
    if (headerSize != kHeaderSize || fileSize != source->size()) {
        return makeError(ErrorCode::Corrupt, "SGPK 文件被截断或版本不符");
    }
    auto headerCopy = header;
    for (std::size_t i = 48; i < 52; ++i) headerCopy[i] = 0;
    if (detail::crc32(headerCopy.data(), 60) != headerCrc) {
        return makeError(ErrorCode::Corrupt, "SGPK 头部校验失败");
    }
    if (sectionCount > (source->size() - kHeaderSize) / kSectionEntrySize) {
        return makeError(ErrorCode::Corrupt, "SGPK 段表超出文件");
    }
    auto const tableBytes = static_cast<std::size_t>(sectionCount) * kSectionEntrySize;
    std::vector<std::uint8_t> table(tableBytes);
    error = source->readAt(kHeaderSize, table.size(), table.data());
    if (!error.ok()) return error.error();

    auto state = std::make_shared<ArchiveState>();
    state->source = std::move(source);
    state->options = options;
    state->sections.reserve(sectionCount);
    Cursor tableCursor(table);
    for (std::uint32_t index = 0; index < sectionCount; ++index) {
        SectionEntry entry;
        std::uint32_t rawType = 0, sectionFlags = 0, entryReserved = 0;
        if (!tableCursor.u32(rawType) || !tableCursor.u32(sectionFlags)
            || !tableCursor.u64(entry.offset) || !tableCursor.u64(entry.stored)
            || !tableCursor.u64(entry.raw) || !tableCursor.u32(entry.crc)
            || !tableCursor.u32(entryReserved)) {
            return makeError(ErrorCode::Corrupt, "SGPK 段表项损坏");
        }
        (void)sectionFlags;
        (void)entryReserved;
        if (entry.offset > state->source->size()
            || entry.stored > state->source->size() - entry.offset) {
            return makeError(ErrorCode::Corrupt, "SGPK 段越界", entry.offset, 0,
                             static_cast<SectionType>(rawType));
        }
        entry.type = static_cast<SectionType>(rawType);
        if (entry.type == SectionType::Pack) state->packSections.push_back(index);
        state->sections.push_back(entry);
    }

    auto const* manifestSection = findSection(*state, SectionType::Manifest);
    if (manifestSection == nullptr) return makeError(ErrorCode::Corrupt, "SGPK 缺少 manifest 段");
    auto manifest = state->readSection(*manifestSection);
    if (!manifest.ok()) return manifest.error();
    state->manifest = std::move(manifest).value();
    if (!parseManifest(*state)) return makeError(ErrorCode::Corrupt, "SGPK manifest 解析失败");

    auto const* editionSection = findSection(*state, SectionType::Edition);
    if (editionSection != nullptr) {
        auto edition = state->readSection(*editionSection);
        if (!edition.ok()) return edition.error();
        if (!parseEditions(*state, edition.value())) {
            return makeError(ErrorCode::Corrupt, "SGPK 版本方言段解析失败");
        }
    }
    state->hasBlockEntitiesSection = findSection(*state, SectionType::BlockEntity) != nullptr;
    state->hasItemsSection = findSection(*state, SectionType::Items) != nullptr;

    if (hasContent(options.content, Content::Blocks)) {
        auto const* paletteSection = findSection(*state, SectionType::Palette);
        if (paletteSection == nullptr) return makeError(ErrorCode::Corrupt, "SGPK 缺少调色板段");
        auto palette = state->readSection(*paletteSection);
        if (!palette.ok()) return palette.error();
        if (!parsePalette(*state, palette.value())) {
            return makeError(ErrorCode::Corrupt, "SGPK 调色板解析失败");
        }
        if (auto const* liquidSection = findSection(*state, SectionType::Liquid)) {
            auto liquid = state->readSection(*liquidSection);
            if (!liquid.ok()) return liquid.error();
            if (!parseLiquids(*state, liquid.value())) {
                return makeError(ErrorCode::Corrupt, "SGPK 附加层段解析失败");
            }
        }
    }
    if (hasContent(options.content, Content::BlockEntities)) {
        if (auto const* entities = findSection(*state, SectionType::BlockEntity)) {
            auto raw = state->readSection(*entities);
            if (!raw.ok()) return raw.error();
            if (!parseBlockEntities(*state, raw.value())) {
                return makeError(ErrorCode::Corrupt, "SGPK 方块实体段解析失败");
            }
        }
    }
    if (hasContent(options.content, Content::Items)) {
        if (auto const* containers = findSection(*state, SectionType::Items)) {
            auto raw = state->readSection(*containers);
            if (!raw.ok()) return raw.error();
            if (!parseItems(*state, raw.value())) {
                return makeError(ErrorCode::Corrupt, "SGPK 容器物品段解析失败");
            }
        }
    }
    if (options.integrity == Integrity::Full) {
        auto verified = state->verifyAllSections();
        if (!verified.ok()) return verified.error();
    }
    return state;
}

} // namespace

Result<void> ArchiveState::verifyAllSections() const {
    for (auto const& section : sections) {
        std::vector<std::uint8_t> scratch;
        auto error = decodeSection(*this, section, scratch);
        if (!error.ok()) return error;
    }
    return {};
}

Archive::Archive(std::shared_ptr<ArchiveState> state) noexcept : mState(std::move(state)) {}

Result<Archive> Archive::open(std::filesystem::path const& path, ArchiveReadOptions options) {
    auto source = std::make_shared<FileSource>(path);
    if (!source->open()) return makeError(ErrorCode::Io, "无法打开 SGPK 文件");
    auto state = openState(std::move(source), options);
    if (!state.ok()) return state.error();
    return Archive(std::move(state).value());
}

Result<Archive> Archive::openBorrowed(std::span<std::uint8_t const> bytes,
                                      ArchiveReadOptions options) {
    auto state = openState(std::make_shared<MemorySource>(bytes), options);
    if (!state.ok()) return state.error();
    return Archive(std::move(state).value());
}

Result<Archive> Archive::openOwned(std::vector<std::uint8_t> bytes, ArchiveReadOptions options) {
    auto state = openState(std::make_shared<MemorySource>(std::move(bytes)), options);
    if (!state.ok()) return state.error();
    return Archive(std::move(state).value());
}

std::size_t Archive::structureCount() const noexcept { return mState->structures.size(); }
std::size_t Archive::packCount() const noexcept { return mState->packSections.size(); }

Content Archive::loadedContent() const noexcept {
    Content content = Content::Metadata;
    if (!mState) return content;
    if (hasContent(mState->options.content, Content::Blocks)) content = content | Content::Blocks;
    if (hasContent(mState->options.content, Content::BlockEntities)
        && mState->hasBlockEntitiesSection) {
        content = content | Content::BlockEntities;
    }
    if (hasContent(mState->options.content, Content::Items) && mState->hasItemsSection) {
        content = content | Content::Items;
    }
    return content;
}

std::optional<StructureView> Archive::structure(std::size_t index) const {
    if (!mState || index >= mState->structures.size()) return std::nullopt;
    return StructureView(mState, index);
}

std::optional<StructureView> Archive::find(std::string_view name) const {
    if (!mState) return std::nullopt;
    for (std::size_t index = 0; index < mState->structures.size(); ++index) {
        if (mState->structures[index].info.name == name) return StructureView(mState, index);
    }
    return std::nullopt;
}

Result<void> Archive::verify() const {
    if (!mState) return makeError(ErrorCode::InvalidArgument, "Archive 为空");
    return mState->verifyAllSections();
}

} // namespace sgpk
