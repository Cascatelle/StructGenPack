#pragma once

// SGPK 只读归档：按需加载段与 pack，返回稳定视图；不依赖 Minecraft 服务端。

#include "sgpk/SgpkFormat.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace sgpk {

inline constexpr std::uint32_t kArchiveAbiVersion = 2;

enum class Content : std::uint32_t {
    Metadata      = 0,
    Blocks        = 1u << 0,
    BlockEntities = 1u << 1,
    Items         = 1u << 2,
    Entities      = 1u << 3,
    All           = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3),
};

[[nodiscard]] constexpr Content operator|(Content lhs, Content rhs) noexcept {
    return static_cast<Content>(static_cast<std::uint32_t>(lhs) | static_cast<std::uint32_t>(rhs));
}

[[nodiscard]] constexpr Content operator&(Content lhs, Content rhs) noexcept {
    return static_cast<Content>(static_cast<std::uint32_t>(lhs) & static_cast<std::uint32_t>(rhs));
}

[[nodiscard]] constexpr bool hasContent(Content set, Content bit) noexcept {
    return (set & bit) == bit;
}

enum class Integrity {
    OnAccess,
    Full,
};

struct ArchiveReadOptions {
    Content     content{Content::Blocks};
    Integrity   integrity{Integrity::OnAccess};
    std::size_t packCacheBytes{8u << 20};
};

enum class ErrorCode {
    InvalidArgument,
    NotFound,
    ContentNotRequested,
    Io,
    Corrupt,
    UnsupportedVersion,
    OutOfMemory,
};

struct Error {
    ErrorCode      code{ErrorCode::Corrupt};
    std::string    message;
    std::uint64_t  fileOffset{};
    std::size_t    structure{};
    SectionType    section{};

    [[nodiscard]] bool ok() const noexcept { return message.empty(); }
};

template <class T>
class Result {
public:
    Result(T value) : mValue(std::move(value)) {}
    Result(Error error) : mValue(std::move(error)) {}

    [[nodiscard]] bool ok() const noexcept { return std::holds_alternative<T>(mValue); }
    T& value() & { return std::get<T>(mValue); }
    T const& value() const& { return std::get<T>(mValue); }
    T&& value() && { return std::get<T>(std::move(mValue)); }
    Error const& error() const noexcept { return std::get<Error>(mValue); }

private:
    std::variant<T, Error> mValue;
};

template <>
class Result<void> {
public:
    Result() : mError(Error{}) {}
    Result(Error error) : mError(std::move(error)) {}

    [[nodiscard]] bool ok() const noexcept { return mError.ok(); }
    Error const& error() const noexcept { return mError; }

private:
    Error mError;
};

struct StructureInfoView {
    std::string_view name;
    std::int32_t     min[3]{};
    std::int32_t     size[3]{};
    std::uint64_t    cells{};
    std::uint32_t    chunks{};
};

struct StateView {
    std::string_view key;
    std::string_view value;
    std::uint8_t     type{8};
};

struct PaletteView {
    std::string_view              name;
    std::span<StateView const>    states;
};

struct ItemView {
    std::uint32_t                    slot{};
    std::string_view                 id;
    std::uint16_t                    count{};
    std::uint16_t                    damage{0xFFFFu};
    std::span<std::uint8_t const>    data;
};

struct ContainerView {
    std::uint64_t                 cell{};
    std::span<ItemView const>     items;
};

struct ChunkView {
    std::int32_t                     origin[3]{};
    std::uint8_t                     size[3]{};
    std::span<std::uint32_t const>   cells;
};

struct ArchiveState;

class BlockContent;
class DecodedGrid;

class StructureView {
public:
    [[nodiscard]] StructureInfoView info() const noexcept;
    [[nodiscard]] Edition edition() const noexcept;
    [[nodiscard]] std::uint32_t editionVersion() const noexcept;
    [[nodiscard]] std::string_view sourcePack() const noexcept;

    [[nodiscard]] std::optional<BlockContent> blocks() const noexcept;
    [[nodiscard]] std::optional<std::span<BlockEntityView const>> blockEntities() const noexcept;
    [[nodiscard]] std::optional<std::span<ContainerView const>> containers() const noexcept;

private:
    friend class Archive;
    StructureView(std::shared_ptr<ArchiveState> state, std::size_t index) noexcept;

    std::shared_ptr<ArchiveState> mState;
    std::size_t                   mIndex{};
};

class DecodedGrid {
public:
    [[nodiscard]] std::span<std::int32_t const> cells() const noexcept { return mCells; }
    [[nodiscard]] std::span<std::int32_t> cellsMutable() noexcept { return mCells; }
    [[nodiscard]] std::vector<std::int32_t> takeCells() noexcept { return std::move(mCells); }

private:
    friend class BlockContent;
    DecodedGrid(std::shared_ptr<ArchiveState> state, std::size_t index,
                std::vector<std::int32_t> cells);

    std::shared_ptr<ArchiveState> mState;
    std::size_t                   mIndex{};
    std::vector<std::int32_t>     mCells;
};

class BlockContent {
public:
    [[nodiscard]] std::span<PaletteView const> palette() const noexcept;
    [[nodiscard]] std::span<LiquidEntry const> liquids() const noexcept;
    [[nodiscard]] Result<DecodedGrid> decode() const;

    using ChunkVisitor = std::function<bool(ChunkView const&)>;
    [[nodiscard]] Result<void> visitChunks(ChunkVisitor const& visitor) const {
        return visitChunksRaw(visitor);
    }

    template <class Visitor>
    [[nodiscard]] Result<void> visitChunks(Visitor&& visitor) const {
        return visitChunksRaw(ChunkVisitor([&](ChunkView const& chunk) {
            return static_cast<bool>(visitor(chunk));
        }));
    }

private:
    friend class StructureView;
    BlockContent(std::shared_ptr<ArchiveState> state, std::size_t index) noexcept;
    [[nodiscard]] Result<void> visitChunksRaw(ChunkVisitor const& visitor) const;

    std::shared_ptr<ArchiveState> mState;
    std::size_t                   mIndex{};
};

class Archive {
public:
    [[nodiscard]] static Result<Archive> open(std::filesystem::path const& path,
                                              ArchiveReadOptions options = {});
    [[nodiscard]] static Result<Archive> openBorrowed(std::span<std::uint8_t const> bytes,
                                                      ArchiveReadOptions options = {});
    [[nodiscard]] static Result<Archive> openOwned(std::vector<std::uint8_t> bytes,
                                                   ArchiveReadOptions options = {});

    Archive(Archive const&) = default;
    Archive(Archive&&) noexcept = default;
    Archive& operator=(Archive const&) = default;
    Archive& operator=(Archive&&) noexcept = default;
    ~Archive() = default;

    [[nodiscard]] std::size_t structureCount() const noexcept;
    [[nodiscard]] std::size_t packCount() const noexcept;
    [[nodiscard]] Content loadedContent() const noexcept;
    [[nodiscard]] std::optional<StructureView> structure(std::size_t index) const;
    [[nodiscard]] std::optional<StructureView> find(std::string_view name) const;
    [[nodiscard]] Result<void> verify() const;

private:
    friend class StructureView;
    friend class BlockContent;
    explicit Archive(std::shared_ptr<ArchiveState> state) noexcept;

    std::shared_ptr<ArchiveState> mState;
};

} // namespace sgpk
