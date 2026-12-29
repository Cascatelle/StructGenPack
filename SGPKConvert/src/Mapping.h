#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace sgpkconvert {

std::string defaultBedrockVersion(std::filesystem::path const& root, std::string& error);
std::string resolveJavaVersion(std::filesystem::path const& root, std::string_view bedrock,
                               std::uint32_t dataVersion, std::string& error);

} // namespace sgpkconvert
