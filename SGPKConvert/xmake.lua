-- SGPKConvert：StructGenPack 仓库内的独立转换器（Java → 基岩方块层）。
-- 构建时链接本仓库的 SGPK 预编译库和外部 StructGen 静态库；不编进 SGPK 静态库。
add_rules("mode.release")
set_languages("c++20")
set_runtimes("MD")

add_requires("fmt 11.2.0")
add_requires("nlohmann_json v3.12.0")

local root = os.scriptdir()
local structgen_root = os.getenv("STRUCTGEN_ROOT") or path.join(root, "..", "..", "StructGen")

target("sgpkconvert")
    set_kind("binary")
    add_cxflags("/utf-8", "/EHa")
    add_packages("fmt", "nlohmann_json")
    add_includedirs(path.join(root, "..", "include"), path.join(structgen_root, "src"))
    add_linkdirs(path.join(structgen_root, "build", "windows", "x64", "release"),
                 path.join(root, "..", "prebuilt", "windows-x64", "lib"))
    add_links("StructGen", "sgpk")
    add_files("src/*.cpp")
