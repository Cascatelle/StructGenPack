# SGPK 预编译静态库（Windows x64）

- 版本：**1.5.0**（格式 1.2）
- 平台：Windows x64，MSVC ABI
- 编译器：MSVC / clang-cl（同一 MSVC ABI），**/MD** 运行时
- 自包含：已合并 miniz（public domain / Unlicense），链接时不需要额外库
- 1.5.0：新增 1.5 的 C++ `Archive` / `ArchiveWriter` 惰性按需接口、流式区块写入
  与 C ABI v2（`sgpk_archive_*`）；旧 C/C++ 接口全部保留
- 1.4.0：格式 1.2，新增 edition/items 可选段与内容掩码

## 内容

```text
prebuilt/windows-x64/
├── include/sgpk.h          # C ABI（旧接口 + v2）
├── include/sgpk/*.h        # C++ 公共头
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

注意：必须使用 **/MD**（动态 CRT）；库内的 `std::vector`/`std::string` 等对象会跨库边界
释放，混用 /MT 或不同 CRT 会出问题。

## 最小示例（C ABI v2，按需读取）

```c
#include "sgpk.h"

sgpk_archive_open_desc open_desc = {
    sizeof(open_desc), SGPK_ARCHIVE_ABI_VERSION,
    "sample.sgpk", NULL, 0,
    SGPK_CONTENT_BLOCKS, 0 /* OnAccess */, 0
};
sgpk_error error;
sgpk_archive* archive = NULL;
if (sgpk_archive_open(&open_desc, &archive, &error) != SGPK_ARCHIVE_OK) return 1;

sgpk_structure_info_view info;
if (sgpk_archive_structure_at(archive, 0, &info, &error) == SGPK_ARCHIVE_OK) {
    /* 逐 16³ 区块消费，不分配整网格 */
    sgpk_archive_visit_chunks(archive, 0, on_chunk, user, &error);
}
sgpk_archive_close(archive);
```

`sgpk_archive_visit_chunks` 的回调收到 `sgpk_chunk_view`，其中 `cells` 的尺寸为
`size[0]*size[1]*size[2]`，顺序为 `(y*dz+z)*dx+x`。完整接口见 `include/sgpk.h`，
设计说明见仓库 `docs/api-c.md` 与 `docs/design/api-performance.md`。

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
