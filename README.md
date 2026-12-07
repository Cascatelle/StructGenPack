# StructGenPack（SGPK）

SGPK 是投影/结构存档的二进制格式：单文件多包封存、可流式随机访问、单结构不受 800 万格限制。
本仓库是格式的**权威实现**（C++20 + miniz）、静态库、跨语言参考解析器与工具链。

格式规范：[docs/format.md](docs/format.md)。

## 目录

```text
StructGenPack/
├── include/sgpk.h            # 稳定 C ABI（Python ctypes / Rust FFI / Go cgo / JS WASM 都用它）
├── src/
│   ├── SgpkFormat.h          # 公共 C++ 类型（StructureInput / Reader / PaletteItem …）
│   ├── SgpkChunk.h           # 区块记录与整条记录编码（模式 0–7）
│   ├── SgpkDetail.h          # varint / deflate / CRC32 / packBits 原语
│   ├── SgpkWriter.cpp        # 写入端（分包、包内去重、分块/整条取舍）
│   ├── SgpkWriterParts.*     # 调色板/附加层/方块实体段编码
│   ├── SgpkReader.cpp        # 读取端（manifest、随机访问解码）
│   ├── SgpkReaderParse.cpp   # manifest / 调色板 / 附加层 / 方块实体解析
│   └── sgpk_c.cpp            # C ABI 实现
├── tests/                    # make_fixture / abi_smoke / bench_shapes / bench_real / convert_litematic
├── conformance/              # sample.sgpk + expected.json + expected.txt
├── reference/                # Python / JS / Rust / Go 参考解析器
├── tools/                    # v0 原型与历史反例脚本（已由 C++ 实现取代）
└── docs/format.md            # 格式规范
```

## 构建与测试

```powershell
cd mods/StructGenPack
XMAKE_STATS=false xmake -y
./build/windows/x64/release/sgpk_make_fixture.exe conformance
./build/windows/x64/release/sgpk_abi_smoke.exe conformance

python -B reference/python/sgpk_reader.py conformance
node reference/js/sgpk.mjs conformance
```

产物 `build/windows/x64/release/sgpk.lib`：静态库（依赖 xmake 的 miniz 包）。

## 预编译库

`prebuilt/windows-x64/` 提供 **v1.1.0 自包含静态库**（已合并 miniz，Windows x64 / MSVC ABI / **/MD**），
含头文件、`SHA256SUMS` 与链接说明，见 [prebuilt/windows-x64/README.md](prebuilt/windows-x64/README.md)。

真实蓝图工具（`sgpk_convert`、`sgpk_bench_real`）需要同级的 `../LitematicaBE-26.60` 提供 `.litematic` 读写：

```powershell
./build/windows/x64/release/sgpk_convert.exe ../LitematicaBE-26.60/../LitematicaBE_PistonAB/schematics/雪花宫殿.litematic out.sgpk
./build/windows/x64/release/sgpk_bench_real.exe ../LitematicaBE_PistonAB/schematics/雪花宫殿.litematic 30
```

## C ABI 用法

### 直接读取（一次拿整个结构）

```c
#include "sgpk.h"

sgpk_structure_data data;
const char* error = NULL;
if (sgpk_load("sample.sgpk", 0, &data, &error) != 0) {
    /* error */
}
/* data.info.size / data.grid（-1 = 默认方块）
   data.palette[p].name / states、data.liquids、data.block_entities 都可用 */
sgpk_free_structure(&data);
```

### 分步读取（随机访问，不整块解码）

```c
sgpk_reader* reader = sgpk_open("sample.sgpk", &error);
if (reader == NULL) { /* error */ }

for (size_t i = 0; i < sgpk_structure_count(reader); ++i) {
    sgpk_structure_info info;
    sgpk_structure_at(reader, i, &info);

    sgpk_palette_item item;
    sgpk_palette_at(reader, i, 0, &item);      /* 0 号是默认方块 */
    size_t liquidCount = sgpk_liquid_count(reader, i);
    sgpk_liquid liquid;
    if (liquidCount > 0) sgpk_liquid_at(reader, i, 0, &liquid);
}
sgpk_close(reader);
```

### 直接创建（写入器）

```c
sgpk_structure_input input = {0};
input.name = "demo";
input.min[0] = input.min[1] = input.min[2] = 0;
input.size[0] = 2; input.size[1] = 1; input.size[2] = 2;
input.palette_count = 2;
input.palette = palette;        /* palette[0] 必须是默认方块（空气） */
input.grid = grid;              /* size 体积，-1 = 默认 */

sgpk_writer* writer = sgpk_writer_create("demo.sgpk", &error);
if (sgpk_writer_add(writer, &input, &error) != 0) { /* error */ }
if (sgpk_writer_finish(writer, &error) != 0) { /* error */ }
printf("wrote %llu bytes\n", (unsigned long long)sgpk_writer_bytes(writer));
sgpk_writer_destroy(writer);
```

完整签名见 `include/sgpk.h`；`sgpk_writer_add` 会复制调色板字符串、网格、附加层和方块实体字节，调用返回后调用方可以立即释放自己的内存。

## 许可

本项目采用 **MIT License**，见 [LICENSE](LICENSE)。内置的 miniz（raw deflate/inflate/CRC32）为 public domain / Unlicense，见 `prebuilt/windows-x64/THIRD_PARTY_NOTICES.md`。

## 跨语言一致性

格式当前为 **1.1**：区块记录带裁剪尺寸 `dx,dy,dz`；结构可选用整条位打包（flags bit0）；区块模式含稀疏列表（6）与全局调色板位打包（7）；附加层与方块实体为独立段。

`conformance/sample.sgpk` 由 C++ 写入端生成；`expected.json` / `expected.txt` 记录每个结构的名字、范围、非默认格数、调色板（含状态类型）和网格 FNV-1a64。任何语言的解析器只要复现同样的值即视为通过。

| 语言 | 方式 | 状态 |
|---|---|---|
| C | 静态库 + `sgpk.h` | 已实跑通过 |
| Python | 纯解析（zlib + crc32） | 已实跑通过 |
| JavaScript/Node | 纯解析（`node:zlib`） | 已实跑通过 |
| Rust | FFI 链接 `sgpk.lib` | 已实跑通过 |
| Go | 纯解析（`compress/flate`） | 源码就绪，本机无 Go 工具链未实跑 |

## 设计边界

- 单结构格数只受 64 位计数限制；写端按 `packTarget`（默认 1 MiB）自动分包，每包独立 CRC。
- 压缩率数据依赖：重复/稀疏/薄片占优，高熵数据最多持平；反例基准见 `tests/bench_shapes.cpp`。
- 读取端只做结构与附加层/方块实体解码，不解释 NBT 语义；方块实体内容由调用方决定。
- 写入端与读取端共享 `SgpkChunk.h` 的编码约定，任何模式变更必须同时更新 `reference/` 下的解析器。
