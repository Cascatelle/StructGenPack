# 다국어 바인딩

SGPK의 형식 세부 사항은 한 곳([형식 규격](format.md))에만 기록됩니다. `reference/` 아래에는 각 언어의 참조 구현이 있으며, 라이브러리로 바로 사용하거나 자신의 바인딩을 작성할 때 대조할 수 있습니다.

| 언어 | 파일 | 읽기 | 쓰기 | 1.2 새 섹션 | 설명 |
|---|---|---|---|---|---|
| C / C++ | `include/sgpk.h` / `include/sgpk/` | ✅ | ✅ | ✅ | 공식 라이브러리, [C ABI](api-c.md), [C++ API](api-cpp.md) 참고 |
| Python | `reference/python/` | ✅ | ✅ | ✅ | 표준 라이브러리만 사용(zlib + crc32) |
| JavaScript | `reference/js/` | ✅ | ✅ | ✅ | Node.js, `node:zlib` |
| Rust | `reference/rust/sgpk_ffi.rs` | ✅ | ✅ | ⚠️ C ABI 사용 가능, 바인딩 보완 필요 | C ABI 바인딩, crate 의존성 없음 |
| Go | `reference/go/` | ✅ | ✅ | ✅ 소스 준비됨 | 표준 라이브러리만 사용; 이 머신에는 Go 툴체인이 없어 실제 실행 안 함 |

> 1.2 새 섹션 = 버전 에디션(type 8)과 컨테이너 아이템(type 9). 섹션이 없으면 모든 읽기 쪽이 Unknown / 빈 아이템으로 폴백합니다.

## 예제 파일

`examples/sample.sgpk`는 두 구조를 포함하며 빠른 시험 실행에 사용할 수 있습니다:

```powershell
python -B reference/python/sgpk_reader.py examples/sample.sgpk
node reference/js/sgpk.mjs examples/sample.sgpk
```

리더는 디렉터리도 받습니다(그 안의 `sample.sgpk`를 자동으로 찾고, 디렉터리에 `expected.json`이 있으면 항목별 비교도 수행).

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

# 읽기 → 다시 쓰기
write_sgpk("out.sgpk", [{
    "name": info["name"], "min": info["min"], "size": info["size"],
    "palette": palette, "grid": grid,
}])
```

명령줄은 다음과 같습니다: `python reference/python/sgpk_writer.py examples/sample.sgpk out.sgpk`.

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

명령줄: `node reference/js/sgpk_writer.mjs examples/sample.sgpk out.sgpk`.

## Rust

`sgpk_ffi.rs`는 읽기와 쓰기를 모두 포함합니다(C ABI 경유):

```powershell
rustc -O reference/rust/sgpk_ffi.rs -o sgpk_ffi.exe `
  -L native=build/windows/x64/release `
  -L native="<xmake 패키지 디렉터리>/m/miniz/3.1.1/<hash>/lib" `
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

명령줄: `go run . examples/sample.sgpk`(읽기) 또는 `go run . write in.sgpk out.sgpk`(읽기+쓰기+재읽기 검증).
이 머신에는 Go 툴체인이 없어 이 구현은 다른 언어와 로직이 일치하지만 **아직 실제 실행하지 않았습니다**.

## 1.2 새 섹션 (Python / JS)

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

JS의 `Reader`는 `entry.edition` / `editionVersion` / `sourcePack` / `containers`를 반환하고, `writeSgpk`는 같은 이름의 필드를 받습니다(`data`는 Buffer/Uint8Array 사용; JS 쓰기 쪽에는 `date` 필드가 없습니다).

## 직접 바인딩 작성

[형식 규격](format.md)에 따라 세 가지만 구현하면 됩니다:

1. header 검증(magic/major/headerSize/fileSize/headerCrc)
2. 섹션 테이블에 따라 압축 해제(raw deflate)하고 manifest + 팔레트 파싱
3. manifest에서 청크/전체 레코드를 찾아 `dx,dy,dz`와 해당 모드 디코딩

쓰기 쪽은 최소한 mode 0/1 + 팩 분할을 지원해야 하며, 나머지 모드는 압축률 최적화입니다.
