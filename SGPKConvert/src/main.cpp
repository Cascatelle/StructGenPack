// SGPKConvert：把 Java 版 SGPK 结构转换为基岩版（方块层，暂不含物品/方块实体转换）。
//
// 依赖：
//   StructGen::ReleaseBlockMap  分 Java/Bedrock 版本的映射与方块组缓存
//   SGPK                        读入/写出 .sgpk（读取掩码只取方块）
#include "Converter.h"
#include "Mapping.h"
#include "sgpk/SgpkFormat.h"
#include "structures/BlockmapPaths.h"
#include "structures/ReleaseBlockMap.h"

#include <fmt/core.h>

#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
namespace structgen = rupina::structures;

namespace {

struct Options {
    fs::path input;
    fs::path output;
    fs::path blockmapDir;
    std::string javaVersion;
    std::string bedrockVersion;
    sgpkconvert::Policy policy{sgpkconvert::Policy::Fail};
    bool sourceJava{};
    bool strict{};
};

struct MapCache {
    fs::path root;
    std::string bedrock;
    std::map<std::string, std::shared_ptr<structgen::ReleaseBlockMap const>> maps;

    std::shared_ptr<structgen::ReleaseBlockMap const> get(std::string const& java, std::string& error) {
        auto found = maps.find(java);
        if (found != maps.end()) return found->second;
        auto map = structgen::ReleaseBlockMap::open(root, java, bedrock, error);
        if (!map) return {};
        found = maps.emplace(java, std::move(map)).first;
        return found->second;
    }
};

void printUsage() {
    fmt::print(
        "sgpkconvert <input.sgpk> -o <output.sgpk> [options]\n"
        "  --blockmap <dir>          StructGen data/blockmap 目录（默认由 STRUCTGEN_BLOCKMAP_DIR 解析）\n"
        "  --java-version <id>       Java 正式版 ID；1.2+ 可由结构 DataVersion 自动匹配，旧 1.1 文件必填\n"
        "  --bedrock-version <id>    Bedrock 目标版本（默认读 release_targets.json 的 default）\n"
        "  --source-edition java     输入没有 edition 段（1.1）时声明源版本，目前只支持 java\n"
        "  --policy fail|stone|air|keep\n"
        "                            未映射方块策略（默认 fail）\n"
        "  --strict                  有未映射/过滤/丢弃时返回非 0\n");
}

Options parseOptions(int argc, char** argv, bool& ok) {
    Options options;
    ok = false;
    std::vector<std::string> args(argv + 1, argv + argc);
    for (std::size_t i = 0; i < args.size(); ++i) {
        auto const& arg = args[i];
        auto const next = [&](std::string& value) {
            if (i + 1 >= args.size()) return false;
            value = args[++i];
            return true;
        };
        if (arg == "-o" || arg == "--output") {
            std::string value;
            if (!next(value)) return options;
            options.output = value;
        } else if (arg == "--blockmap") {
            std::string value;
            if (!next(value)) return options;
            options.blockmapDir = value;
        } else if (arg == "--java-version") {
            std::string value;
            if (!next(value)) return options;
            options.javaVersion = value;
        } else if (arg == "--bedrock-version") {
            std::string value;
            if (!next(value)) return options;
            options.bedrockVersion = value;
        } else if (arg == "--source-edition") {
            std::string value;
            if (!next(value) || value != "java") return options;
            options.sourceJava = true;
        } else if (arg == "--policy") {
            std::string value;
            if (!next(value)) return options;
            if (value == "fail") options.policy = sgpkconvert::Policy::Fail;
            else if (value == "stone") options.policy = sgpkconvert::Policy::Stone;
            else if (value == "air") options.policy = sgpkconvert::Policy::Air;
            else if (value == "keep") options.policy = sgpkconvert::Policy::Keep;
            else return options;
        } else if (arg == "--strict") {
            options.strict = true;
        } else if (arg == "-h" || arg == "--help") {
            printUsage();
            return options;
        } else if (!arg.empty() && arg[0] != '-' && options.input.empty()) {
            options.input = arg;
        } else {
            return options;
        }
    }
    ok = !options.input.empty() && !options.output.empty();
    return options;
}

int convertAll(sgpk::Reader const& reader, Options const& options, fs::path const& root,
               std::string const& bedrock, std::vector<sgpk::StructureInput>& structures,
               std::vector<sgpkconvert::StructureResult>& results) {
    MapCache maps{root, bedrock, {}};
    std::string error;
    for (std::size_t index = 0; index < reader.structureCount(); ++index) {
        auto const edition = reader.edition(index);
        if (edition != sgpk::Edition::Java && !options.sourceJava) {
            fmt::print(stderr,
                       "结构 {} 不是 Java 版（edition={}）；旧文件请加 --source-edition java\n",
                       index, static_cast<unsigned>(edition));
            return 2;
        }
        auto java = options.javaVersion;
        if (java.empty()) {
            java = sgpkconvert::resolveJavaVersion(root, bedrock, reader.editionVersion(index), error);
            if (java.empty()) {
                fmt::print(stderr, "结构 {} 无法选择 Java 源版本：{}\n", index, error);
                return 2;
            }
        }
        auto map = maps.get(java, error);
        if (!map) {
            fmt::print(stderr, "映射表加载失败（{} -> {}）：{}\n", java, bedrock, error);
            return 2;
        }
        sgpkconvert::StructureResult result;
        auto const converted = sgpkconvert::convertStructure(reader, index, *map, options.policy, result);
        if (!converted.ok) {
            fmt::print(stderr, "结构 {} 转换失败：{}\n", index, converted.message);
            return 3;
        }
        results.push_back(std::move(result));
        structures.push_back(std::move(results.back().structure));
    }
    return 0;
}

int writeAndReport(Options const& options, std::vector<sgpk::StructureInput> const& structures,
                   std::vector<sgpkconvert::StructureResult> const& results) {
    sgpk::WriteOptions writeOptions;
    writeOptions.mask = sgpk::ContentMask::Blocks;
    std::size_t bytes = 0;
    auto const writeError = sgpk::writeSgpk(options.output, structures, writeOptions, &bytes);
    if (!writeError.ok()) {
        fmt::print(stderr, "写出失败：{}\n", writeError.message);
        return 2;
    }
    for (auto const& result : results) {
        auto const& c = result.counters;
        fmt::print(
            "结构 {}：mapped={} filtered={} dropped={} unknown={} context_required={} liquid={}\n",
            result.name, c.mapped, c.filtered, c.dropped, c.unknown, c.contextRequired, c.liquidCells);
    }
    fmt::print("写出 {}（{} 字节，{} 个结构）\n", options.output.string(), bytes, structures.size());
    if (!options.strict) return 0;
    for (auto const& result : results) {
        auto const& c = result.counters;
        if (c.unknown > 0 || c.filtered > 0 || c.dropped > 0) return 3;
    }
    return 0;
}

int runConversion(Options const& options) {
    if (!options.blockmapDir.empty()) structgen::setBlockmapDir(options.blockmapDir);
    auto const blockmapRoot = structgen::blockmapDir();
    if (blockmapRoot.empty()) {
        fmt::print(stderr, "找不到映射表：请用 --blockmap 或设置 STRUCTGEN_BLOCKMAP_DIR\n");
        return 2;
    }
    std::string error;
    auto const bedrock = options.bedrockVersion.empty()
        ? sgpkconvert::defaultBedrockVersion(blockmapRoot, error)
        : options.bedrockVersion;
    if (bedrock.empty()) {
        fmt::print(stderr, "无法确定 Bedrock 目标版本：{}\n", error);
        return 2;
    }

    sgpk::ReadOptions readOptions;
    readOptions.mask = sgpk::ContentMask::Blocks;
    sgpk::Reader reader;
    auto const openError = reader.open(options.input, readOptions);
    if (!openError.ok()) {
        fmt::print(stderr, "打开输入失败：{}\n", openError.message);
        return 2;
    }
    if (reader.structureCount() == 0) {
        fmt::print(stderr, "输入文件没有结构\n");
        return 2;
    }

    std::vector<sgpk::StructureInput> structures;
    std::vector<sgpkconvert::StructureResult> results;
    structures.reserve(reader.structureCount());
    results.reserve(reader.structureCount());
    auto const convertCode = convertAll(reader, options, blockmapRoot, bedrock, structures, results);
    if (convertCode != 0) return convertCode;
    return writeAndReport(options, structures, results);
}

} // namespace

int main(int argc, char** argv) {
    bool optionsOk = false;
    auto const options = parseOptions(argc, argv, optionsOk);
    if (!optionsOk) {
        printUsage();
        return 1;
    }
    return runConversion(options);
}
