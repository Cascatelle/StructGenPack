# SGPK 预编译静态库（Windows x64）

- 版本：**1.4.0**（格式 1.2）
- 平台：Windows x64，MSVC ABI
- 编译器：clang-cl，**/MD** 运行时
- 自包含：已合并 miniz（public domain / Unlicense），链接时不需要额外库
- 新增：C ABI 写入器（`sgpk_writer_*`，直接创建 .sgpk）、`sgpk_load` 一次读取、附加层/方块实体 getter
- 1.3.0：C++ 命名空间由 `litematicabe::core::sgpk` 改为 `sgpk`（C ABI 不变）
- 1.4.0：格式 1.2，新增可选段 edition（版本方言）与 items（容器物品）；新增读取/写入内容掩码

## 内容

```text
prebuilt/windows-x64/
├── include/sgpk.h          # C ABI
├── include/sgpk/*.h        # C++ 公共头（SgpkFormat.h 等）
├── lib/sgpk.lib            # 静态库（含 miniz）
├── VERSION
├── SHA256SUMS
└── README.md
```

## 链接

C（MSVC / clang-cl）：

```bat
cl /nologo /MD app.c lib\sgpk.lib
```

C++（需要 C++ 运行时；库本身是 C++20 编译的）：

```bat
cl /nologo /MD /EHsc app.cpp lib\sgpk.lib
```

CMake：

```cmake
add_library(sgpk STATIC IMPORTED)
set_target_properties(sgpk PROPERTIES
    IMPORTED_LOCATION "${SGPK_DIR}/lib/sgpk.lib"
    INTERFACE_INCLUDE_DIRECTORIES "${SGPK_DIR}/include")
target_link_libraries(app PRIVATE sgpk)
```

注意：必须使用 **/MD**（动态 CRT）；库内的 `std::vector`/`std::string` 等对象会跨库边界释放，混用 /MT 或不同 CRT 会出问题。

## 最小示例

```c
#include "sgpk.h"

const char* error = NULL;
sgpk_reader* reader = sgpk_open("sample.sgpk", &error);
if (!reader) return 1;

for (uint32_t i = 0; i < sgpk_structure_count(reader); ++i) {
    sgpk_structure_info info = sgpk_structure(reader, i);
    int32_t* grid = NULL;
    if (sgpk_decode(reader, i, &grid) == 0) {
        /* grid 长度 = info.size[0]*size[1]*size[2]，-1 表示默认方块 */
        for (int32_t p = 0; p < info.palette_count; ++p) {
            sgpk_palette_item item = sgpk_palette(reader, i, (uint32_t)p);
            /* item.name / item.state_count … */
        }
        sgpk_free(grid);
    }
}
sgpk_close(reader);
```

完整 API 见 `include/sgpk.h`，格式说明见仓库 `docs/format.md`。

## 校验

```text
sha256sum -c SHA256SUMS
```

## 从源码构建

```powershell
cd mods/StructGenPack
XMAKE_STATS=false xmake -y
# 产物：build/windows/x64/release/sgpk.lib（未合并 miniz）
```

Linux/macOS 需要自行用 CMake 或 xmake 编译 `src/*.cpp` 并链接 miniz；本仓库暂未发布其它平台的预编译库。
