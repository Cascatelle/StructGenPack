# Multi-Language Bindings

SGPK's format details are written in one place only (the [Format specification](format.md)); `reference/` holds each language's reference implementation,
which can be used directly as a library or consulted when writing your own bindings.

| Language | Files | Read | Write | 1.2 new sections | Notes |
|---|---|---|---|---|---|
| C / C++ | `include/sgpk.h` / `include/sgpk/` | ✅ | ✅ | ✅ | Official library; see [C ABI](api-c.md), [C++ API](api-cpp.md) |
| Python | `reference/python/` | ✅ | ✅ | ✅ | Pure standard library (zlib + crc32) |
| JavaScript | `reference/js/` | ✅ | ✅ | ✅ | Node.js, `node:zlib` |
| Rust | `reference/rust/sgpk_ffi.rs` | ✅ | ✅ | ⚠️ C ABI available; bindings pending | Binds the C ABI, no crate dependencies |
| Go | `reference/go/` | ✅ | ✅ | ✅ source ready | Pure standard library; no Go toolchain on this machine, not actually run |

> 1.2 new sections = version dialect (type 8) and container items (type 9). When the sections are missing, all readers fall back to Unknown / empty items.

## Sample File

`examples/sample.sgpk` contains two structures and can be used for a quick run:

```powershell
python -B reference/python/sgpk_reader.py examples/sample.sgpk
node reference/js/sgpk.mjs examples/sample.sgpk
```

The reader also accepts a directory (it automatically finds `sample.sgpk` inside; if the directory contains `expected.json`, it additionally performs an item-by-item comparison).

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

# read → write back
write_sgpk("out.sgpk", [{
    "name": info["name"], "min": info["min"], "size": info["size"],
    "palette": palette, "grid": grid,
}])
```

The command line equivalent is: `python reference/python/sgpk_writer.py examples/sample.sgpk out.sgpk`.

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

Command line: `node reference/js/sgpk_writer.mjs examples/sample.sgpk out.sgpk`.

## Rust

`sgpk_ffi.rs` contains both reading and writing (via the C ABI):

```powershell
rustc -O reference/rust/sgpk_ffi.rs -o sgpk_ffi.exe `
  -L native=build/windows/x64/release `
  -L native="<xmake package dir>/m/miniz/3.1.1/<hash>/lib" `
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

Command line: `go run . examples/sample.sgpk` (read) or `go run . write in.sgpk out.sgpk` (read + write + read-back verification).
There is no Go toolchain on this machine; this implementation follows the same logic as the other languages but **has not been actually run**.

## 1.2 New Sections (Python / JS)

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

The JS `Reader` returns `entry.edition` / `editionVersion` / `sourcePack` / `containers`;
`writeSgpk` accepts the same-named fields (`data` uses Buffer/Uint8Array).

## Writing Your Own Bindings

You only need to implement three things per the [Format specification](format.md):

1. Verify the header (magic/major/headerSize/fileSize/headerCrc)
2. Decompress by the section table (raw deflate) and parse the manifest + palette
3. Locate chunk/whole-structure records via the manifest, decode `dx,dy,dz` and the corresponding mode

The writer needs to support mode 0/1 + pack splitting at minimum; the other modes are compression-ratio optimizations.
