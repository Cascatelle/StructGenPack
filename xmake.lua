--[[
    StructGenPack（SGPK）：投影/结构存档格式的静态库。
    独立项目，纯 MIT；不依赖任何游戏服务端或外部结构工具。

    产物：
      sgpk   静态库（C++ 编解码 + 稳定 C ABI）

    用法：
      XMAKE_STATS=false xmake -y
      # 产物：build/windows/x64/release/sgpk.lib

    预编译库见 prebuilt/windows-x64/，使用方式见 docs/build.md。
]]

add_rules("mode.release")
add_requires("miniz")

target("sgpk")
    set_kind("static")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include")
    add_files("src/*.cpp")

target("sgpk_selftest")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include")
    add_files("src/*.cpp", "tests/sgpk_selftest.cpp")

target("sgpk_cabi_test")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include")
    add_files("src/*.cpp", "tests/sgpk_c_abi_test.cpp")

target("sgpk_bench")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include")
    add_files("src/*.cpp", "tests/sgpk_bench.cpp")
    if is_plat("windows") then
        add_syslinks("psapi")
    end

target("sgpk_fixtures_test")
    set_kind("binary")
    set_languages("c++20")
    add_cxflags("/utf-8")
    add_packages("miniz")
    add_includedirs("include")
    add_deps("sgpk")
    add_files("tests/sgpk_fixtures_test.cpp")
    local fixture_dir = path.join(os.projectdir(), "tests", "fixtures", "real")
    add_defines('SGPK_REAL_FIXTURE_DIR="' .. string.gsub(fixture_dir, "\\", "/") .. '"')
