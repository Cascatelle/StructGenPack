#include "SgpkWriterInternal.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace sgpk {
namespace {

std::atomic<std::uint64_t> gTempCounter{0};

} // namespace

std::filesystem::path makeTempPath(std::filesystem::path const& target, char const* tag) {
    auto const stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto const counter = gTempCounter.fetch_add(1, std::memory_order_relaxed);
    auto path = target;
    path += ".sgpk-";
    path += tag;
    path += "-";
    path += std::to_string(stamp);
    path += "-";
    path += std::to_string(counter);
    path += ".tmp";
    return path;
}

Result<void> atomicReplace(std::filesystem::path const& source,
                           std::filesystem::path const& target) {
#ifdef _WIN32
    if (MoveFileExW(source.wstring().c_str(), target.wstring().c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0) {
        return makeError(ErrorCode::Io, "无法原子替换 SGPK 目标文件");
    }
    return {};
#else
    std::error_code error;
    std::filesystem::rename(source, target, error);
    if (error) return makeError(ErrorCode::Io, "无法替换 SGPK 目标文件");
    return {};
#endif
}

DeflateSection::DeflateSection(std::filesystem::path const& target, char const* tag, int level)
    : mPath(makeTempPath(target, tag)), mBuffer(64 * 1024), mLevel(level) {}

DeflateSection::~DeflateSection() {
    if (mStreamOpen) mz_deflateEnd(&mStream);
    mOut.close();
    std::error_code error;
    std::filesystem::remove(mPath, error);
}

Result<void> DeflateSection::start() {
    if (mStarted) return {};
    mOut.open(mPath, std::ios::binary | std::ios::trunc);
    if (!mOut) return makeError(ErrorCode::Io, "无法创建 SGPK 临时段文件");
    mStream = mz_stream{};
    if (mz_deflateInit2(&mStream, mLevel, MZ_DEFLATED, -MZ_DEFAULT_WINDOW_BITS, 9,
                        MZ_DEFAULT_STRATEGY) != MZ_OK) {
        return makeError(ErrorCode::Io, "SGPK 压缩器初始化失败");
    }
    mStreamOpen = true;
    mStarted = true;
    return {};
}

Result<void> DeflateSection::writeOutput(std::span<std::uint8_t const> bytes) {
    if (bytes.empty()) return {};
    mOut.write(reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!mOut) return makeError(ErrorCode::Io, "SGPK 临时段写入失败");
    mStored += bytes.size();
    mCrc = static_cast<std::uint32_t>(mz_crc32(mCrc, bytes.data(), bytes.size()));
    return {};
}

Result<void> DeflateSection::write(std::span<std::uint8_t const> bytes) {
    auto started = start();
    if (!started.ok()) return started;
    auto const* input = bytes.data();
    std::size_t remaining = bytes.size();
    constexpr std::size_t kChunk = 1u << 20;
    while (remaining != 0) {
        auto const chunk = std::min(remaining, kChunk);
        mStream.next_in = const_cast<std::uint8_t*>(input);
        mStream.avail_in = static_cast<unsigned int>(chunk);
        input += chunk;
        remaining -= chunk;
        mRaw += chunk;
        while (mStream.avail_in != 0) {
            mStream.next_out = mBuffer.data();
            mStream.avail_out = static_cast<unsigned int>(mBuffer.size());
            auto const status = mz_deflate(&mStream, MZ_NO_FLUSH);
            if (status != MZ_OK && status != MZ_BUF_ERROR) {
                return makeError(ErrorCode::Io, "SGPK 段压缩失败");
            }
            auto const produced = mBuffer.size() - mStream.avail_out;
            auto wrote = writeOutput(std::span<std::uint8_t const>(mBuffer.data(), produced));
            if (!wrote.ok()) return wrote;
            if (status == MZ_BUF_ERROR && produced == 0) {
                return makeError(ErrorCode::Io, "SGPK 段压缩停滞");
            }
        }
    }
    return {};
}

Result<void> DeflateSection::writeU8(std::uint8_t value) {
    return write(std::span<std::uint8_t const>(&value, 1));
}

Result<void> DeflateSection::writeU16(std::uint16_t value) {
    std::uint8_t bytes[2] = {static_cast<std::uint8_t>(value & 0xFF),
                             static_cast<std::uint8_t>((value >> 8) & 0xFF)};
    return write(bytes);
}

Result<void> DeflateSection::writeU32(std::uint32_t value) {
    std::uint8_t bytes[4]{};
    for (int i = 0; i < 4; ++i) bytes[i] = static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF);
    return write(bytes);
}

Result<void> DeflateSection::writeVarint(std::uint64_t value) {
    std::uint8_t bytes[10]{};
    std::size_t count = 0;
    do {
        auto const byte = static_cast<std::uint8_t>(value & 0x7F);
        value >>= 7;
        bytes[count++] = static_cast<std::uint8_t>(byte | (value != 0 ? 0x80 : 0x00));
    } while (value != 0);
    return write(std::span<std::uint8_t const>(bytes, count));
}

Result<void> DeflateSection::writeString(std::string_view text) {
    if (text.size() > 65535) return makeError(ErrorCode::InvalidArgument, "SGPK 字符串超过 65535 字节");
    auto wrote = writeU16(static_cast<std::uint16_t>(text.size()));
    if (!wrote.ok()) return wrote;
    return write(std::span<std::uint8_t const>(reinterpret_cast<std::uint8_t const*>(text.data()),
                                               text.size()));
}

Result<void> DeflateSection::finish() {
    if (mFinished) return {};
    auto started = start();
    if (!started.ok()) return started;
    mStream.next_in = nullptr;
    mStream.avail_in = 0;
    for (;;) {
        mStream.next_out = mBuffer.data();
        mStream.avail_out = static_cast<unsigned int>(mBuffer.size());
        auto const status = mz_deflate(&mStream, MZ_FINISH);
        if (status != MZ_OK && status != MZ_STREAM_END && status != MZ_BUF_ERROR) {
            return makeError(ErrorCode::Io, "SGPK 段压缩收尾失败");
        }
        auto const produced = mBuffer.size() - mStream.avail_out;
        auto wrote = writeOutput(std::span<std::uint8_t const>(mBuffer.data(), produced));
        if (!wrote.ok()) return wrote;
        if (status == MZ_STREAM_END) break;
        if (status == MZ_BUF_ERROR && produced == 0) {
            return makeError(ErrorCode::Io, "SGPK 段压缩收尾停滞");
        }
    }
    mz_deflateEnd(&mStream);
    mStreamOpen = false;
    mOut.flush();
    if (!mOut) return makeError(ErrorCode::Io, "SGPK 临时段刷盘失败");
    mOut.close();
    mFinished = true;
    return {};
}

BodyFile::BodyFile(std::filesystem::path const& target, char const* tag)
    : mPath(makeTempPath(target, tag)) {}

BodyFile::~BodyFile() {
    mOut.close();
    std::error_code error;
    std::filesystem::remove(mPath, error);
}

Result<void> BodyFile::open() {
    mOut.open(mPath, std::ios::binary | std::ios::trunc);
    if (!mOut) return makeError(ErrorCode::Io, "无法创建 SGPK 临时正文文件");
    return {};
}

Result<void> BodyFile::append(std::uint8_t const* data, std::size_t size) {
    if (size == 0) return {};
    mOut.write(reinterpret_cast<char const*>(data), static_cast<std::streamsize>(size));
    if (!mOut) return makeError(ErrorCode::Io, "SGPK 临时正文写入失败");
    mSize += size;
    return {};
}

Result<WriterSectionRecord> BodyFile::appendBytes(SectionType type,
                                                  std::span<std::uint8_t const> bytes,
                                                  std::uint64_t rawSize) {
    auto const offset = mSize;
    auto error = append(bytes.data(), bytes.size());
    if (!error.ok()) return error.error();
    return WriterSectionRecord{type, offset, bytes.size(), rawSize,
                               detail::crc32(bytes.data(), bytes.size())};
}

Result<WriterSectionRecord> BodyFile::appendSection(SectionType type, DeflateSection const& section) {
    if (!section.finished()) return makeError(ErrorCode::InvalidArgument, "SGPK 段尚未压缩完成");
    std::ifstream input(section.path(), std::ios::binary);
    if (!input) return makeError(ErrorCode::Io, "无法打开 SGPK 临时段");
    auto const offset = mSize;
    std::vector<std::uint8_t> buffer(64 * 1024);
    std::uint64_t copied = 0;
    while (copied < section.storedSize()) {
        auto const want = static_cast<std::size_t>(
            std::min<std::uint64_t>(buffer.size(), section.storedSize() - copied));
        input.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(want));
        if (static_cast<std::size_t>(input.gcount()) != want) {
            return makeError(ErrorCode::Io, "SGPK 临时段读取失败");
        }
        auto const error = append(buffer.data(), want);
        if (!error.ok()) return error.error();
        copied += want;
    }
    return WriterSectionRecord{type, offset, section.storedSize(), section.rawSize(), section.crc()};
}

Result<void> BodyFile::flush() {
    mOut.flush();
    if (!mOut) return makeError(ErrorCode::Io, "SGPK 临时正文刷盘失败");
    return {};
}

} // namespace sgpk
