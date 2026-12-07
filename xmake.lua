--[[
    StructGenPack（SGPK）：投影/结构存档格式的静态库与工具链。
    独立于 LitematicaBE 仓库；插件通过源码或静态库引用本目录。

    产物：
      sgpk               静态库（编解码 + C ABI）
      sgpk_make_fixture  生成 conformance/ 夹具
      sgpk_abi_smoke     纯 C ABI 冒烟
      sgpk_bench_shapes  压缩率/反例基准
      sgpk_bench_real    真实蓝图性能基准（需要同级 LitematicaBE-26.60）
      sgpk_convert       .litematic → .sgpk 转换（需要同级 LitematicaBE-26.60）

    用法（PowerShell）：
      XMAKE_STATS=false xmake -P mods/StructGenPack -y
      ./build/windows/x64/release/sgpk_make_fixture.exe conformance
      ./build/windows/x64/release/sgpk_abi_smoke.exe conformance
]]

add_rules("mode.release")
add_requires("miniz")

local project_dir = os.projectdir()
local plugin      = path.join(project_dir, "..", "LitematicaBE-26.60")
local plugin_src  = path.join(plugin, "src")

target("sgpk")
    set_kind("static")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include")
    add_files("src/*.cpp")

target("sgpk_make_fixture")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include")
    add_files("tests/make_fixture.cpp")
    add_deps("sgpk")

target("sgpk_abi_smoke")
    set_kind("binary")
    set_languages("c11", "c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include")
    add_files("tests/abi_smoke.c")
    add_deps("sgpk")

target("sgpk_bench_shapes")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include", plugin_src)
    add_files(
        "tests/bench_shapes.cpp",
        path.join(plugin_src, "LitematicaBE/core/schematic/LitematicWriter.cpp"),
        path.join(plugin_src, "LitematicaBE/core/nbt/NbtTag.cpp"),
        path.join(plugin_src, "LitematicaBE/core/nbt/NbtWriter.cpp"),
        path.join(plugin_src, "LitematicaBE/core/util/TextEncoding.cpp")
    )
    add_deps("sgpk")

target("sgpk_bench_real")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include", plugin_src)
    add_files(
        "tests/bench_real.cpp",
        path.join(plugin_src, "LitematicaBE/core/schematic/LitematicFile.cpp"),
        path.join(plugin_src, "LitematicaBE/core/schematic/LitematicWriter.cpp"),
        path.join(plugin_src, "LitematicaBE/core/nbt/NbtTag.cpp"),
        path.join(plugin_src, "LitematicaBE/core/nbt/NbtWriter.cpp"),
        path.join(plugin_src, "LitematicaBE/core/util/TextEncoding.cpp")
    )
    add_deps("sgpk")

target("sgpk_convert")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include", plugin_src)
    add_files(
        "tests/convert_litematic.cpp",
        path.join(plugin_src, "LitematicaBE/core/schematic/LitematicFile.cpp"),
        path.join(plugin_src, "LitematicaBE/core/nbt/NbtTag.cpp"),
        path.join(plugin_src, "LitematicaBE/core/nbt/NbtWriter.cpp"),
        path.join(plugin_src, "LitematicaBE/core/util/TextEncoding.cpp")
    )
    add_deps("sgpk")

target("sgpk2mcstructure")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include", plugin_src)
    add_files(
        "tools/sgpk2mcstructure.cpp",
        path.join(plugin_src, "LitematicaBE/core/schematic/McstructureWriter.cpp"),
        path.join(plugin_src, "LitematicaBE/core/schematic/McstructureFile.cpp"),
        path.join(plugin_src, "LitematicaBE/core/schematic/LitematicFile.cpp"),
        path.join(plugin_src, "LitematicaBE/core/nbt/NbtTag.cpp"),
        path.join(plugin_src, "LitematicaBE/core/nbt/NbtWriter.cpp"),
        path.join(plugin_src, "LitematicaBE/core/util/TextEncoding.cpp")
    )
    add_deps("sgpk")

target("mcstructure2sgpk")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include", plugin_src)
    add_files(
        "tools/mcstructure2sgpk.cpp",
        path.join(plugin_src, "LitematicaBE/core/schematic/McstructureFile.cpp"),
        path.join(plugin_src, "LitematicaBE/core/schematic/LitematicFile.cpp"),
        path.join(plugin_src, "LitematicaBE/core/nbt/NbtTag.cpp"),
        path.join(plugin_src, "LitematicaBE/core/nbt/NbtWriter.cpp"),
        path.join(plugin_src, "LitematicaBE/core/util/TextEncoding.cpp")
    )
    add_deps("sgpk")

target("sgpk_abi_write")
    set_kind("binary")
    set_languages("c11", "c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include")
    add_files("tests/abi_write.c")
    add_deps("sgpk")

target("sgpk_verify")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include")
    add_files("tools/sgpk_verify.cpp")
    add_deps("sgpk")
