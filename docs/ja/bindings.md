# 多言語バインディング

SGPK の形式の詳細は一箇所（[フォーマット仕様](format.md)）にのみ書かれています；`reference/` 以下に各言語のリファレンス実装があり、
そのままライブラリとして使うことも、見比べて独自のバインディングを書くこともできます。

| 言語 | ファイル | 読み取り | 書き込み | 1.2 新セクション | 説明 |
|---|---|---|---|---|---|
| C / C++ | `include/sgpk.h` / `include/sgpk/` | ✅ | ✅ | ✅ | 公式ライブラリ。[C ABI](api-c.md)、[C++ API](api-cpp.md) を参照 |
| Python | `reference/python/` | ✅ | ✅ | ✅ | 標準ライブラリのみ（zlib + crc32） |
| JavaScript | `reference/js/` | ✅ | ✅ | ✅ | Node.js、`node:zlib` |
| Rust | `reference/rust/sgpk_ffi.rs` | ✅ | ✅ | ⚠️ C ABI は使用可能、バインディングは未整備 | C ABI をバインド、crate 依存なし |
| Go | `reference/go/` | ✅ | ✅ | ✅ ソースは準備済み | 標準ライブラリのみ；本機に Go ツールチェーンがないため未実行 |

> 1.2 新セクション = バージョンダイアレクト（type 8）とコンテナ物品（type 9）。セクションが欠けている場合、すべての読み取り側は Unknown / 空の物品にフォールバックします。

## サンプルファイル

`examples/sample.sgpk` は 2 つの構造物を含み、素早い試運転に使えます：

```powershell
python -B reference/python/sgpk_reader.py examples/sample.sgpk
node reference/js/sgpk.mjs examples/sample.sgpk
```

リーダーはディレクトリも受け付けます（その中の `sample.sgpk` を自動的に探す；ディレクトリに `expected.json` があれば項目ごとの比較も追加で行う）。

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

コマンドラインは次と同等です：`python reference/python/sgpk_writer.py examples/sample.sgpk out.sgpk`。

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

コマンドライン：`node reference/js/sgpk_writer.mjs examples/sample.sgpk out.sgpk`。

## Rust

`sgpk_ffi.rs` は読み取りと書き込みの両方を含みます（C ABI 経由）：

```powershell
rustc -O reference/rust/sgpk_ffi.rs -o sgpk_ffi.exe `
  -L native=build/windows/x64/release `
  -L native="<xmake パッケージディレクトリ>/m/miniz/3.1.1/<hash>/lib" `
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

コマンドライン：`go run . examples/sample.sgpk`（読み取り）または `go run . write in.sgpk out.sgpk`（読み取り + 書き込み + 再読み取り検証）。
本機には Go ツールチェーンがないため、この実装は他の言語のロジックと一致していますが **未実行** です。

## 1.2 新セクション（Python / JS）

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

JS の `Reader` は `entry.edition` / `editionVersion` / `sourcePack` / `containers` を返し、
`writeSgpk` は同名のフィールドを受け付けます（`data` は Buffer/Uint8Array を使用；JS 書き込み側に `date` フィールドはありません）。

## 独自のバインディングを書く

[フォーマット仕様](format.md) に従って次の 3 つを実装するだけで済みます：

1. header を検証する（magic/major/headerSize/fileSize/headerCrc）
2. セクションテーブルに従って展開し（raw deflate）、manifest + パレットを解析する
3. manifest からチャンク/全体レコードを見つけ、`dx,dy,dz` と対応するモードを解く

書き込み側は最低限 mode 0/1 + パック分割をサポートすればよく、その他のモードは圧縮率の最適化です。
