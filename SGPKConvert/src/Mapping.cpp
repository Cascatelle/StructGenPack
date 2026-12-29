#include "Mapping.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <stdexcept>
#include <vector>

namespace sgpkconvert {
namespace {
using Json = nlohmann::json;

Json readJson(std::filesystem::path const& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("打不开 " + path.generic_string());
    return Json::parse(in);
}

std::string failure(std::string const& message, std::exception const& error) {
    return message + "：" + error.what();
}
} // namespace

std::string defaultBedrockVersion(std::filesystem::path const& root, std::string& error) {
    error.clear();
    try {
        auto const doc = readJson(root / "release_targets.json");
        auto const version = doc.at("default").get<std::string>();
        if (!doc.at("targets").contains(version))
            throw std::runtime_error("default 不在 targets 中");
        return version;
    } catch (std::exception const& ex) {
        error = failure("读取 release_targets.json 失败", ex);
        return {};
    }
}

std::string resolveJavaVersion(std::filesystem::path const& root, std::string_view bedrock,
                               std::uint32_t dataVersion, std::string& error) {
    error.clear();
    if (!dataVersion) {
        error = "结构没有 Java DataVersion，无法自动选档";
        return {};
    }
    try {
        auto const index = readJson(root / "releases" / std::string(bedrock) / "index.json");
        auto const schema = index.at("schema").get<int>();
        if (schema != 1 && schema != 2) throw std::runtime_error("索引 schema 不支持");
        std::vector<std::string> matches;
        for (auto const& [name, profile] : index.at("profiles").items()) {
            auto const version = profile.find("dataVersion");
            if (version != profile.end() && version->is_number_integer()
                && version->get<std::uint32_t>() == dataVersion) matches.push_back(name);
        }
        if (matches.empty()) {
            error = "没有与 Java DataVersion " + std::to_string(dataVersion) + " 对应的正式版档";
            return {};
        }
        if (matches.size() != 1) {
            error = "Java DataVersion " + std::to_string(dataVersion) + " 对应多个正式版档，请用 --java-version 指定";
            return {};
        }
        return matches.front();
    } catch (std::exception const& ex) {
        error = failure("读取 Java 版本索引失败", ex);
        return {};
    }
}

} // namespace sgpkconvert
