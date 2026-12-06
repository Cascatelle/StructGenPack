"""旧版（v0 原型）反例测量，已由 C++ 权威基准取代。

当前结果请看 tools/sgpk-lib/tests/bench_shapes.cpp（对比真实 .litematic 写入）。
本脚本仅保留作历史对照，读取/写入的是 v0 原型布局。
"""

from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from sgpk import Reader, Writer, litematic_baseline  # noqa: E402

OUT = Path("build/sgpk/counterexamples")


def solid(name, sx, sy, sz):
    states = ["minecraft:air", "minecraft:stone"]
    cells = {(x, y, z): 1 for x in range(sx) for y in range(sy) for z in range(sz)}
    return name, states, (sx, sy, sz), cells


def shell(name, size, thickness=1):
    states = ["minecraft:air", "minecraft:stone_bricks", "minecraft:oak_planks"]
    cells = {}
    s = size
    for x in range(s):
        for y in range(s):
            for z in range(s):
                edge = (
                    x < thickness or x >= s - thickness
                    or y < thickness or y >= s - thickness
                    or z < thickness or z >= s - thickness
                )
                if edge:
                    cells[(x, y, z)] = 1 if (x + y + z) % 7 else 2
    return name, states, (s, s, s), cells


def sparse(name, size, step=7):
    states = ["minecraft:air", "minecraft:stone"]
    cells = {}
    for y in range(size):
        for z in range(size):
            for x in range(size):
                if (x * 7 + y * 13 + z * 29) % step == 0:
                    cells[(x, y, z)] = 1
    return name, states, (size, size, size), cells


def noise(name, size, palette_n=256):
    states = ["minecraft:air"] + [f"minecraft:noise_{i}" for i in range(1, palette_n)]
    cells = {}
    for y in range(size):
        for z in range(size):
            for x in range(size):
                v = (x * 73856093 ^ y * 19349663 ^ z * 83492791) % palette_n
                if v:
                    cells[(x, y, z)] = v
    return name, states, (size, size, size), cells


def checker(name, size):
    states = ["minecraft:air", "minecraft:stone", "minecraft:glass"]
    cells = {}
    for y in range(size):
        for z in range(size):
            for x in range(size):
                cells[(x, y, z)] = 1 + ((x + y + z) & 1)
    return name, states, (size, size, size), cells


def measure(name, states, size, cells):
    OUT.mkdir(parents=True, exist_ok=True)
    path = OUT / f"{name}.sgpk"
    writer = Writer()
    writer.add_structure(name, (0, 0, 0), size, cells, states)
    writer.write(path)
    sgpk = path.stat().st_size
    base = litematic_baseline(states, size, cells)
    reader = Reader(path)
    decoded = reader.decode(0)
    expected = {k: v for k, v in cells.items() if v}
    ok = decoded == expected
    ratio = base / sgpk if sgpk else 0.0
    print(
        f"{name:20s} cells={size[0]*size[1]*size[2]:>10,}  filled={len(cells):>9,}  "
        f"litematic≈{base:>10,}  sgpk={sgpk:>10,}  ratio={ratio:6.2f}x  roundtrip={'OK' if ok else 'FAIL'}"
    )
    return ratio, ok


def main():
    cases = [
        solid("plane_1024x1x1", 1024, 1, 1),
        solid("line_4096x1x1", 4096, 1, 1),
        solid("floor_256x1x256", 256, 1, 256),
        solid("wall_1024x64x1", 1024, 64, 1),
        shell("shell_64", 64),
        sparse("sparse_128", 128),
        noise("noise256_64", 64),
        checker("checker_64", 64),
        solid("tiny_1x1x1", 1, 1, 1),
    ]
    worst = []
    for case in cases:
        ratio, ok = measure(*case)
        worst.append((ratio, case[0], ok))
    worst.sort()
    print("\n最差 3 项：")
    for ratio, name, ok in worst[:3]:
        print(f"  {name}: {ratio:.2f}x")
    print("[ok] 全部往返一致" if all(w[2] for w in worst) else "[FAIL] 存在往返不一致")


if __name__ == "__main__":
    main()
