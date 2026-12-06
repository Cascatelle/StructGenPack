// 生成跨语言一致性夹具：conformance/sample.sgpk + expected.json + expected.txt
// 由 C++ 写入端产出，其它语言的参考解析器都拿它自检。

#include "sgpk/SgpkFormat.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace sgpk = litematicabe::core::sgpk;

std::uint64_t fnvGrid(std::vector<std::int32_t> const& grid) {
    std::uint64_t hash = 1469598103934665603ull;
    for (auto const value : grid) {
        auto const raw = static_cast<std::uint32_t>(value);
        for (int byte = 0; byte < 4; ++byte) {
            hash ^= static_cast<std::uint8_t>((raw >> (8 * byte)) & 0xFF);
            hash *= 1099511628211ull;
        }
    }
    return hash;
}

std::string jsonEscape(std::string const& text) {
    std::string out;
    for (char const ch : text) {
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    return out;
}

sgpk::StructureInput makeStructure(std::string name, std::int32_t minX, std::int32_t minY, std::int32_t minZ) {
    sgpk::StructureInput structure;
    structure.name    = std::move(name);
    structure.size[0] = 9;
    structure.size[1] = 5;
    structure.size[2] = 7;
    structure.min[0]  = minX;
    structure.min[1]  = minY;
    structure.min[2]  = minZ;

    auto add = [&](std::string stateName, std::vector<sgpk::StateEntry> states) {
        sgpk::PaletteItem item;
        item.name   = std::move(stateName);
        item.states = std::move(states);
        structure.palette.push_back(std::move(item));
    };
    add("minecraft:air", {});
    add("minecraft:stone", {});
    add("minecraft:oak_stairs", {{"weirdo_direction", "2", 3}, {"upside_down_bit", "1", 1}});
    add("minecraft:test_string", {{"variant", "demo", 8}});

    structure.grid.assign(static_cast<std::size_t>(structure.volume()), -1);
    for (std::int32_t x = 0; x < structure.size[0]; ++x) {
        for (std::int32_t y = 0; y < structure.size[1]; ++y) {
            for (std::int32_t z = 0; z < structure.size[2]; ++z) {
                auto const value = (x * 7 + y * 3 + z * 11) % 4;
                if (value != 0) {
                    structure.grid[static_cast<std::size_t>(x) * structure.size[1] * structure.size[2]
                                   + static_cast<std::size_t>(y) * structure.size[2]
                                   + static_cast<std::size_t>(z)] = value;
                }
            }
        }
    }
    return structure;
}

void writeJsonItem(std::ofstream& out, sgpk::PaletteItem const& item) {
    out << "{\"name\":\"" << jsonEscape(item.name) << "\",\"states\":[";
    for (std::size_t s = 0; s < item.states.size(); ++s) {
        if (s != 0) out << ',';
        out << "{\"key\":\"" << jsonEscape(item.states[s].key) << "\",\"value\":\""
            << jsonEscape(item.states[s].value) << "\",\"type\":" << static_cast<int>(item.states[s].type)
            << '}';
    }
    out << "]}";
}

} // namespace

int main(int argc, char** argv) {
    auto const dir = std::filesystem::path(argc > 1 ? argv[1] : "conformance");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    std::vector<sgpk::StructureInput> structures{
        makeStructure("small", 0, 0, 0),
        makeStructure("offset", 100, -20, 7),
    };

    std::size_t bytes = 0;
    auto const error  = sgpk::writeSgpk(dir / "sample.sgpk", structures, {}, &bytes);
    if (!error.ok()) {
        std::printf("fixture write failed: %s\n", error.message.c_str());
        return 1;
    }

    std::ofstream json(dir / "expected.json");
    json << "{\n  \"format\":\"SGPK\",\n  \"version\":[" << sgpk::kVersionMajor << ','
         << sgpk::kVersionMinor << "],\n  \"bytes\":" << bytes << ",\n  \"structures\":[\n";
    for (std::size_t index = 0; index < structures.size(); ++index) {
        auto const& structure = structures[index];
        json << "    {\"name\":\"" << jsonEscape(structure.name) << "\",\"min\":[" << structure.min[0] << ','
             << structure.min[1] << ',' << structure.min[2] << "],\"size\":[" << structure.size[0] << ','
             << structure.size[1] << ',' << structure.size[2] << "],\"cells\":";
        std::uint64_t cells = 0;
        for (auto const value : structure.grid) {
            if (value >= 0) ++cells;
        }
        json << cells << ",\"palette\":[";
        for (std::size_t p = 0; p < structure.palette.size(); ++p) {
            if (p != 0) json << ',';
            writeJsonItem(json, structure.palette[p]);
        }
        json << "],\"grid_fnv1a64\":\"0x" << std::hex << fnvGrid(structure.grid) << std::dec << "\"}";
        json << (index + 1 < structures.size() ? ",\n" : "\n");
    }
    json << "  ]\n}\n";

    std::ofstream text(dir / "expected.txt");
    for (auto const& structure : structures) {
        std::uint64_t cells = 0;
        for (auto const value : structure.grid) {
            if (value >= 0) ++cells;
        }
        text << structure.name << ' ' << structure.size[0] << ' ' << structure.size[1] << ' '
             << structure.size[2] << ' ' << cells << " 0x" << std::hex << fnvGrid(structure.grid) << std::dec
             << '\n';
    }

    std::printf("fixture: %zu B, %zu structures -> %s\n", bytes, structures.size(),
                (dir / "sample.sgpk").string().c_str());
    return 0;
}
