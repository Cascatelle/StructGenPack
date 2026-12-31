# 多语言绑定

SGPK 的格式细节只写在一处（[格式规范](format.md)）；`reference/` 下是各语言的参考实现，
可以直接当库用，也可以对照着写自己的绑定。

| 语言 | 文件 | 读取 | 写入 | 1.2 新段 | 说明 |
|---|---|---|---|---|---|
| C / C++ | `include/sgpk.h` / `include/sgpk/` | ✅ | ✅ | ✅ | 官方库，见 [C ABI](api-c.md)、[C++ API](api-cpp.md) |
| Python | `reference/python/` | ✅ | ✅ | ✅ | 纯标准库（zlib + crc32） |
| JavaScript | `reference/js/` | ✅ | ✅ | ✅ | Node.js，`node:zlib` |
| Rust | `reference/rust/sgpk_ffi.rs` | ✅ | ✅ | ⚠️ C ABI 可用，绑定待补 | 绑定 C ABI，无 crate 依赖 |
| Go | `reference/go/` | ✅ | ✅ | ✅ 源码就绪 | 纯标准库；本机无 Go 工具链，未实跑 |

> 1.2 新段 = 版本方言（type 8）与容器物品（type 9）。缺段时所有读取端回退为 Unknown / 空物品。

## 示例文件

`examples/sample.sgpk` 包含两个结构，可用于快速试跑：

```powershell
python -B reference/python/sgpk_reader.py examples/sample.sgpk
node reference/js/sgpk.mjs examples/sample.sgpk
```

读取器也接受一个目录（自动找其中的 `sample.sgpk`；若目录里有 `expected.json` 则额外做逐项比对）。

## Python

```python
import sys
sys.path.insert(0, "reference/python")
from sgpk_reader import Reader, fnv_grid
from sgpk_writer import write_sgpk

reader = Reader("examples/sample.sgpk")
info = reader.structures[0]
palette = reader.palettes[0]
grid = reader.decode_grid(0)
print(info["name"], info["size"], len(palette), hex(fnv_grid(grid)))

# 读 → 写回
write_sgpk("out.sgpk", [{
    "name": info["name"], "min": info["min"], "size": info["size"],
    "palette": palette, "grid": grid,
}])
```

命令行等价于：`python reference/python/sgpk_writer.py examples/sample.sgpk out.sgpk`。

## JavaScript / Node.js

```js
import { Reader } from "./reference/js/sgpk.mjs";
import { writeSgpk } from "./reference/js/sgpk_writer.mjs";

const reader = new Reader("examples/sample.sgpk");
const info = reader.structures[0];
const grid = Array.from(reader.decodeGrid(0));
writeSgpk("out.sgpk", [{
    name: info.name, min: info.min, size: info.size,
    palette: reader.palettes[0], grid,
}]);
```

命令行：`node reference/js/sgpk_writer.mjs examples/sample.sgpk out.sgpk`。

## Rust

`sgpk_ffi.rs` 同时包含读取与写入（通过 C ABI）：

```powershell
rustc -O reference/rust/sgpk_ffi.rs -o sgpk_ffi.exe `
  -L native=build/windows/x64/release `
  -L native="<xmake 包目录>/m/miniz/3.1.1/<hash>/lib" `
  -l static=sgpk -l static=miniz

./sgpk_ffi.exe examples/sample.sgpk out_rust.sgpk
```

## Go

```go
reader, err := Open("examples/sample.sgpk")
grid, err := reader.DecodeGrid(0)
size, err := WriteSgpk("out.sgpk", []WriterStructure{{
    Name: reader.structs[0].Name, Min: reader.structs[0].Min,
    Size: reader.structs[0].Size, Palette: toWriterPalette(reader.palettes[0]),
    Grid: grid,
}})
```

命令行：`go run . examples/sample.sgpk`（读）或 `go run . write in.sgpk out.sgpk`（读+写+回读校验）。
本机没有 Go 工具链，这段实现与其它语言逻辑一致但**尚未实跑**。

## 1.2 新段（Python / JS）

```python
from sgpk_reader import Reader
from sgpk_writer import write_sgpk

reader = Reader("examples/sample.sgpk")
info = reader.structures[0]
print(info["edition"], info["edition_version"], info["source_pack"], info["containers"])

write_sgpk("out.sgpk", [{
    "name": "demo", "min": [0, 0, 0], "size": [2, 1, 2],
    "palette": [{"name": "minecraft:air", "states": []},
                {"name": "minecraft:stone", "states": []}],
    "grid": [1, 1, 1, 1],
    "edition": 1, "edition_version": 4790, "source_pack": "packname",
    "containers": [{"cell": 1, "items": [
        {"slot": 3, "id": "minecraft:diamond", "count": 5, "damage": 0, "data": b""},
    ]}],
}])
```

JS 的 `Reader` 返回 `entry.edition` / `editionVersion` / `sourcePack` / `containers`，
`writeSgpk` 接受同名字段（`data` 用 Buffer/Uint8Array；JS 写入端没有 `date` 字段）。

## 自己写绑定

只需要按[格式规范](format.md)实现三件事：

1. 校验 header（magic/major/headerSize/fileSize/headerCrc）
2. 按段表解压（raw deflate）并解析 manifest + 调色板
3. 按 manifest 找到区块/整条记录，解 `dx,dy,dz` 与对应模式

写入端最少需要支持 mode 0/1 + 分包；其余模式是压缩率优化。
