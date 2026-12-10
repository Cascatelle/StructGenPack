# 构建与预编译库

SGPK 是独立的 C++20 静态库：不依赖 Minecraft 服务端、不依赖 HologramLib，也不需要
LeviLamina。唯一第三方依赖是 miniz（raw deflate / inflate / CRC32，public domain）。

## 从源码构建

```powershell
cd mods/StructGenPack
XMAKE_STATS=false xmake -y
```

产物：

```text
build/windows/x64/release/sgpk.lib
```

xmake 会通过包管理拉取 miniz；链接静态库时还需同时链接 miniz（预编译包已合并，见下）。

### 手动编译（任意编译器）

```powershell
clang++ -std=c++20 -O2 -Iinclude -c src/*.cpp
# 再链接 miniz 与上一步的 .o
```

或把 `src/*.cpp` 与 `include/` 一起加进你的 CMake/xmake 工程。要求：

- C++20
- 小端平台（Windows x64 / Linux x64 / macOS ARM64 等均满足）
- 与调用方一致的 C++ 运行时（MSVC 编译器请统一 `/MD`）

## 预编译库

`prebuilt/windows-x64/` 提供 v1.4.0 的 Windows x64 静态库：

```text
prebuilt/windows-x64/
├── include/sgpk.h + include/sgpk/*.h
├── lib/sgpk.lib             # 已合并 miniz，自包含
├── LICENSE / VERSION / SHA256SUMS
└── README.md                # 链接示例与注意事项
```

- 编译器：clang-cl；运行时：**/MD**
- 库内包含 `std::vector` / `std::string` 等 C++ 对象，调用方必须使用相同 CRT（/MD），
  混用 /MT 或不同运行库会出问题
- C 程序也可以链接（对象里带有 `/DEFAULTLIB` 指令），推荐用 C++ 链接器或
  `clang-cl /MD app.c sgpk.lib`

CMake：

```cmake
add_library(sgpk STATIC IMPORTED)
set_target_properties(sgpk PROPERTIES
    IMPORTED_LOCATION "${SGPK_DIR}/lib/sgpk.lib"
    INTERFACE_INCLUDE_DIRECTORIES "${SGPK_DIR}/include")
target_link_libraries(app PRIVATE sgpk)
```

## 平台与产物

| 平台 | 产物 | 状态 |
|---|---|---|
| Windows x64（MSVC ABI） | `sgpk.lib` | 已发布预编译包 |
| Linux / macOS | `libsgpk.a` | 源码构建，未发布预编译包 |

跨平台没有格式差异：`.sgpk` 文件与 CPU 架构、字节序无关的字段都按小端定义，
所以任意平台写出的文件可以被其它平台读取。

## 版本

- 格式版本：1.2（`sgpk_format_major/minor`）
- 库版本字符串：`SGPK 1.4.0`
- 预编译包版本：见 `prebuilt/windows-x64/VERSION`

## 校验预编译包

```text
sha256sum -c prebuilt/windows-x64/SHA256SUMS
```

## 许可

MIT，见仓库根目录 [LICENSE](../LICENSE)；miniz 为 public domain / Unlicense。
