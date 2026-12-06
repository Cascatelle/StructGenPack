"""SGPK 参考实现（v0 原型，已被 C++ 实现取代）。

注意：C++ 版已升级到格式 1.1（区块裁剪尺寸、结构级整条兜底、manifest flags），
本文件保留为最早的原型布局，**不要**拿它生成文件给 C++ 读取。
压缩率与反例请用 tools/sgpk-lib/tests/bench_shapes.cpp。

设计目标：分块（16³）调色板 + 均匀块/RLE/位打包三种编码，按包（pack）落盘并逐包 CRC 封存，
manifest 记录结构与区块索引，读取可随机访问、写入自动分包。压缩用 deflate（生产端用 miniz）。
"""
from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass, field
from pathlib import Path

MAGIC = b"SGPK"
VERSION = (1, 0)
HEADER_SIZE = 64
SECTION_ENTRY = struct.Struct("<IIQQQII")  # type, flags, off, stored, raw, crc, reserved
HEADER = struct.Struct("<4sHHIIQIIQQII8x")
SEC_MANIFEST, SEC_PALETTE, SEC_PACK = 1, 2, 4
CHUNK = 16
CELLS = CHUNK ** 3
PACK_TARGET = 1 << 20  # 1 MiB 未压缩即换包


def _ceil_log2(n: int) -> int:
    return max(1, (n - 1).bit_length())


def _varint(v: int) -> bytes:
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        out.append(b | (0x80 if v else 0))
        if not v:
            return bytes(out)


def _read_varint(buf: bytes, pos: int) -> tuple[int, int]:
    v = shift = 0
    while True:
        b = buf[pos]
        pos += 1
        v |= (b & 0x7F) << shift
        if not b & 0x80:
            return v, pos
        shift += 7


def pack_bits(ids: list[int], width: int) -> bytes:
    out = bytearray()
    acc = bits = 0
    for v in ids:
        acc |= v << bits
        bits += width
        while bits >= 8:
            out.append(acc & 0xFF)
            acc >>= 8
            bits -= 8
    if bits:
        out.append(acc & 0xFF)
    return bytes(out)


def unpack_bits(buf: bytes, width: int, count: int) -> list[int]:
    out = []
    acc = bits = pos = 0
    mask = (1 << width) - 1
    for _ in range(count):
        while bits < width:
            acc |= buf[pos] << bits
            pos += 1
            bits += 8
        out.append(acc & mask)
        acc >>= width
        bits -= width
    return out


def encode_palette(strings: list[str]) -> bytes:
    """全局调色板：排序后做前缀压缩，名称/状态串在真实实现里来自 SG 的规范状态串。"""
    out = bytearray(struct.pack("<I", len(strings)))
    prev = b""
    for s in strings:
        raw = s.encode("utf-8")
        common = 0
        while common < min(len(prev), len(raw)) and prev[common] == raw[common]:
            common += 1
        out += _varint(common) + _varint(len(raw) - common) + raw[common:]
        prev = raw
    return bytes(out)


def decode_palette(buf: bytes, pos: int) -> tuple[list[str], int]:
    (count,) = struct.unpack_from("<I", buf, pos)
    pos += 4
    out, prev = [], b""
    for _ in range(count):
        common, pos = _read_varint(buf, pos)
        tail, pos = _read_varint(buf, pos)
        raw = prev[:common] + buf[pos:pos + tail]
        pos += tail
        out.append(raw.decode("utf-8"))
        prev = raw
    return out, pos


def _local_table(local: dict[int, int]) -> bytes:
    order = sorted(local, key=local.get)
    return struct.pack("<H", len(order)) + b"".join(_varint(v) for v in order)


def encode_chunk(ids: list[int]) -> bytes:
    """ids: 4096 个全局调色板下标（块内顺序 y,z,x）。返回最小表示（首字节为 mode）。"""
    first = ids[0]
    if all(v == first for v in ids):
        return b"\x00" + struct.pack("<I", first)

    local: dict[int, int] = {}
    local_ids = []
    for v in ids:
        li = local.get(v)
        if li is None:
            li = local[v] = len(local)
        local_ids.append(li)
    lc = len(local)
    width = _ceil_log2(lc)
    table = _local_table(local)
    bitpack = b"\x01" + table + struct.pack("<B", width) + pack_bits(local_ids, width)

    runs = bytearray(b"\x02" + table)
    i = 0
    while i < len(ids):
        j = i + 1
        while j < len(ids) and ids[j] == ids[i]:
            j += 1
        runs += _varint(j - i) + _varint(local[ids[i]])
        i = j

    # 列式 RLE：每根 (z,x) 竖列单独跑 length，适合地形层。
    columns = bytearray(b"\x03" + table)
    for z in range(CHUNK):
        for x in range(CHUNK):
            y = 0
            while y < CHUNK:
                base = (y * CHUNK + z) * CHUNK + x
                gid = ids[base]
                run = 1
                while y + run < CHUNK and ids[((y + run) * CHUNK + z) * CHUNK + x] == gid:
                    run += 1
                columns += _varint(run) + _varint(local[gid])
                y += run

    return min((bytes(bitpack), bytes(runs), bytes(columns)), key=len)


def decode_chunk(body: bytes) -> list[int]:
    mode = body[0]
    pos = 1
    if mode == 0:
        (gid,) = struct.unpack_from("<I", body, pos)
        return [gid] * CELLS
    (lc,) = struct.unpack_from("<H", body, pos)
    pos += 2
    table = []
    for _ in range(lc):
        gid, pos = _read_varint(body, pos)
        table.append(gid)
    if mode == 1:
        width = body[pos]
        pos += 1
        local = unpack_bits(body[pos:], width, CELLS)
        return [table[v] for v in local]
    if mode == 2:
        out = []
        while len(out) < CELLS:
            run, pos = _read_varint(body, pos)
            li, pos = _read_varint(body, pos)
            out += [table[li]] * run
        return out
    if mode == 3:
        out = [0] * CELLS
        for z in range(CHUNK):
            for x in range(CHUNK):
                y = 0
                while y < CHUNK:
                    run, pos = _read_varint(body, pos)
                    li, pos = _read_varint(body, pos)
                    gid = table[li]
                    for k in range(run):
                        out[((y + k) * CHUNK + z) * CHUNK + x] = gid
                    y += run
        return out
    raise ValueError(f"unknown chunk mode {mode}")


def _crc(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


@dataclass
class Structure:
    name: str
    min: tuple[int, int, int]
    size: tuple[int, int, int]
    # cells: (x,y,z)->palette index，坐标相对 min；只存非空气/非默认格
    cells: dict[tuple[int, int, int], int] = field(default_factory=dict)


class Writer:
    def __init__(self, default_index: int = 0):
        self.default = default_index
        self.structures: list[Structure] = []
        self.palette: list[str] = []
        self._palette_map: dict[str, int] = {}

    def intern(self, state: str) -> int:
        idx = self._palette_map.get(state)
        if idx is None:
            idx = self._palette_map[state] = len(self.palette)
            self.palette.append(state)
        return idx

    def add_structure(self, name: str, min_xyz, size, cells, palette_states=None) -> None:
        if palette_states:
            for s in palette_states:
                self.intern(s)
        self.structures.append(Structure(name, tuple(min_xyz), tuple(size), dict(cells)))

    def _chunk_ids(self, st: Structure, cx, cy, cz) -> list[int]:
        ids = []
        ox, oy, oz = st.min
        for y in range(CHUNK):
            for z in range(CHUNK):
                for x in range(CHUNK):
                    wx, wy, wz = cx * CHUNK + x - ox, cy * CHUNK + y - oy, cz * CHUNK + z - oz
                    ids.append(st.cells.get((wx, wy, wz), self.default))
        return ids

    def write(self, path) -> dict:
        packs: list[bytes] = []
        pack = bytearray()
        manifest = bytearray(struct.pack("<HH", *VERSION))
        manifest += struct.pack("<H", len(self.structures))
        for st in self.structures:
            (ox, oy, oz), (sx, sy, sz) = st.min, st.size
            if sx <= 0 or sy <= 0 or sz <= 0:
                raise ValueError("size must be positive")
            cx0, cx1 = ox // CHUNK, (ox + sx - 1) // CHUNK
            cy0, cy1 = oy // CHUNK, (oy + sy - 1) // CHUNK
            cz0, cz1 = oz // CHUNK, (oz + sz - 1) // CHUNK
            entries = []
            pack_refs: dict[bytes, int] = {}
            for cy in range(cy0, cy1 + 1):
                for cz in range(cz0, cz1 + 1):
                    for cx in range(cx0, cx1 + 1):
                        body = encode_chunk(self._chunk_ids(st, cx, cy, cz))
                        prev = pack_refs.get(body)
                        emit = body if prev is None else b"\x04" + _varint(prev)
                        if len(pack) + len(emit) > PACK_TARGET and pack:
                            packs.append(bytes(pack))
                            pack = bytearray()
                            pack_refs = {}
                            prev = None
                            emit = body
                        if prev is None:
                            pack_refs[body] = len(pack)
                        entries.append((cx, cy, cz, len(packs), len(pack)))
                        pack += emit
            if pack:
                packs.append(bytes(pack))
                pack = bytearray()
            name = st.name.encode("utf-8")
            gx, gy, gz = cx1 - cx0 + 1, cy1 - cy0 + 1, cz1 - cz0 + 1
            bitmap = bytearray((gx * gy * gz + 7) // 8)
            for cx, cy, cz, _, _ in entries:
                idx = ((cy - cy0) * gz + (cz - cz0)) * gx + (cx - cx0)
                bitmap[idx >> 3] |= 1 << (idx & 7)
            manifest += struct.pack("<H", len(name)) + name
            manifest += struct.pack("<iii", ox, oy, oz) + struct.pack("<iii", sx, sy, sz)
            manifest += struct.pack("<QI", len(st.cells), len(entries))
            manifest += bytes(bitmap)
            prev_pack = prev_off = 0
            for _, _, _, pack_id, off in entries:
                if pack_id == prev_pack:
                    manifest += _varint(0) + _varint(off - prev_off)
                else:
                    manifest += _varint(pack_id - prev_pack) + _varint(off)
                prev_pack, prev_off = pack_id, off

        pal = encode_palette(self.palette)
        sections = []
        sections.append((SEC_MANIFEST, zlib.compress(bytes(manifest), 9), len(manifest)))
        sections.append((SEC_PALETTE, zlib.compress(pal, 9), len(pal)))
        for p in packs:
            sections.append((SEC_PACK, zlib.compress(p, 9), len(p)))

        off = HEADER_SIZE + SECTION_ENTRY.size * len(sections)
        table, body = bytearray(), bytearray()
        for stype, stored, raw in sections:
            table += SECTION_ENTRY.pack(stype, 0, off + len(body), len(stored), raw, _crc(stored), 0)
            body += stored
        total = off + len(body)
        header = HEADER.pack(MAGIC, VERSION[0], VERSION[1], HEADER_SIZE, 0, total,
                             len(sections), 0, off, len(sections[0][1]), 0, 0)
        header = header[:60]
        header += struct.pack("<I", _crc(header))
        data = bytes(header) + bytes(table) + bytes(body)
        Path(path).write_bytes(data)
        return {"bytes": len(data), "packs": len(packs)}


class Reader:
    def __init__(self, path):
        self.data = Path(path).read_bytes()
        magic, major, minor, hsize, flags, size, nsec, _, moff, msize, _, _ = \
            HEADER.unpack_from(self.data, 0)
        if magic != MAGIC or major != VERSION[0]:
            raise ValueError("bad SGPK header")
        if size != len(self.data):
            raise ValueError("truncated SGPK")
        self.sections = []
        by_type = {}
        for i in range(nsec):
            stype, stflags, off, stored, raw, crc, _ = SECTION_ENTRY.unpack_from(
                self.data, HEADER_SIZE + i * SECTION_ENTRY.size)
            blob = self.data[off:off + stored]
            if len(blob) != stored or _crc(blob) != crc:
                raise ValueError(f"section {i} checksum mismatch")
            payload = zlib.decompress(blob)
            self.sections.append((stype, payload, raw))
            by_type[stype] = payload
        self.packages = [s[1] for s in self.sections if s[0] == SEC_PACK]
        self.palette, _ = decode_palette(by_type[SEC_PALETTE], 0)
        self.structures = self._read_manifest(by_type[SEC_MANIFEST])

    def _chunk_body(self, pack: bytes, off: int) -> bytes:
        # 包内去重：引用指回本包中较早的内联记录（只一跳）。
        if pack[off] == 4:
            target, _ = _read_varint(pack, off + 1)
            if target >= off or target >= len(pack):
                raise ValueError("bad chunk reference")
            return pack[target:]
        return pack[off:]

    def _read_manifest(self, buf):
        major, minor, count = struct.unpack_from("<HHH", buf, 0)
        pos = 6
        out = []
        for _ in range(count):
            (n,) = struct.unpack_from("<H", buf, pos)
            pos += 2
            name = buf[pos:pos + n].decode("utf-8")
            pos += n
            ox, oy, oz, sx, sy, sz = struct.unpack_from("<iiiiii", buf, pos)
            pos += 24
            cell_count, nchunk = struct.unpack_from("<QI", buf, pos)
            pos += 12
            cx0, cx1 = ox // CHUNK, (ox + sx - 1) // CHUNK
            cy0, cy1 = oy // CHUNK, (oy + sy - 1) // CHUNK
            cz0, cz1 = oz // CHUNK, (oz + sz - 1) // CHUNK
            gx, gy, gz = cx1 - cx0 + 1, cy1 - cy0 + 1, cz1 - cz0 + 1
            nbits = gx * gy * gz
            bitmap = buf[pos:pos + (nbits + 7) // 8]
            pos += (nbits + 7) // 8
            chunks = []
            prev_pack = prev_off = 0
            for idx in range(nbits):
                if not (bitmap[idx >> 3] >> (idx & 7)) & 1:
                    continue
                rest, cx = divmod(idx, gx)
                cy, cz = divmod(rest, gz)
                delta, pos = _read_varint(buf, pos)
                off, pos = _read_varint(buf, pos)
                pack_id = prev_pack + delta
                off = off if delta else prev_off + off
                chunks.append((cx0 + cx, cy0 + cy, cz0 + cz, pack_id, off))
                prev_pack, prev_off = pack_id, off
            assert len(chunks) == nchunk, (len(chunks), nchunk)
            out.append({"name": name, "min": (ox, oy, oz), "size": (sx, sy, sz),
                        "chunks": chunks, "cellCount": cell_count})
        return out

    def decode(self, index: int) -> dict[tuple[int, int, int], int]:
        st = self.structures[index]
        ox, oy, oz = st["min"]
        cells = {}
        for cx, cy, cz, pack_id, off in st["chunks"]:
            ids = decode_chunk(self._chunk_body(self.packages[pack_id], off))
            i = 0
            for y in range(CHUNK):
                for z in range(CHUNK):
                    for x in range(CHUNK):
                        v = ids[i]
                        i += 1
                        if v != 0:
                            cells[(cx * CHUNK + x - ox, cy * CHUNK + y - oy, cz * CHUNK + z - oz)] = v
        return cells


def litematic_baseline(states: list[str], size, cells: dict) -> int:
    """近似 .litematic 口径：全局调色板 + 单一长数组位打包 + gzip。"""
    palette = list(dict.fromkeys(states))
    index = {s: i for i, s in enumerate(palette)}
    width = _ceil_log2(len(palette))
    sx, sy, sz = size
    total = sx * sy * sz
    ids = [0] * total
    for (x, y, z), v in cells.items():
        if 0 <= x < sx and 0 <= y < sy and 0 <= z < sz:
            ids[y * sx * sz + z * sx + x] = v
    packed = pack_bits(ids, width)
    pal = "\n".join(palette).encode("utf-8")
    return len(zlib.compress(packed, 9)) + len(zlib.compress(pal, 9)) + 64


def _hash(*parts: int) -> int:
    h = 2166136261
    for p in parts:
        h = ((h ^ (p & 0xFFFFFFFF)) * 16777619) & 0xFFFFFFFF
    return h


def synth_terrain(sx, sy, sz):
    states = ["minecraft:air", "minecraft:stone", "minecraft:dirt", "minecraft:grass_block",
              "minecraft:sand", "minecraft:water", "minecraft:oak_leaves"]
    cells = {}
    for z in range(sz):
        for x in range(sx):
            h = 8 + _hash(x, z, 7) % max(1, sy // 3)
            for y in range(h):
                idx = 1 if y < h - 4 else (2 if y < h - 1 else 3)
                cells[(x, y, z)] = idx
            if h < sy:
                cells[(x, h, z)] = 5  # water surface
    return states, cells


def synth_build(sx, sy, sz):
    states = ["minecraft:air", "minecraft:stone_bricks", "minecraft:oak_planks",
              "minecraft:glass", "minecraft:oak_stairs[facing=north,half=bottom,shape=straight,waterlogged=false]"]
    cells = {}
    for z in range(sz):
        for x in range(sx):
            if 0 <= x < 3 or sx - 4 <= x < sx or 0 <= z < 3 or sz - 4 <= z < sz:
                for y in range(min(sy, 12)):
                    cells[(x, y, z)] = 1 if y % 7 else 2
    for x in range(4, sx - 4, 3):
        for z in range(4, sz - 4, 3):
            if _hash(x, z, 3) % 3 == 0:
                for y in range(1, 6):
                    cells[(x, y, z)] = 2
                cells[(x, 6, z)] = 4
    return states, cells


def synth_random(sx, sy, sz, palette_n=200):
    states = [f"minecraft:test_block_{i}[variant={i % 7},axis=Y]" for i in range(palette_n)]
    states[0] = "minecraft:air"
    cells = {}
    for y in range(sy):
        for z in range(sz):
            for x in range(sx):
                v = _hash(x, y, z, 11) % palette_n
                if v:
                    cells[(x, y, z)] = v
    return states, cells


def synth_detail(sx, sy, sz, n=200, per_chunk=6):
    """全局调色板很大、但每个 16³ 块只用少数状态：检验局部调色板收益。"""
    states = [f"minecraft:decor_{i}[variant={i % 9}]" for i in range(n)]
    states[0] = "minecraft:air"
    cells = {}
    for y in range(sy):
        for z in range(sz):
            for x in range(sx):
                base = 1 + _hash(x // CHUNK, y // CHUNK, z // CHUNK, 5) % (n - per_chunk)
                cells[(x, y, z)] = base + _hash(x, y, z, 13) % per_chunk
    return states, cells


def benchmark(tag, states, size, cells):
    w = Writer()
    w.add_structure(tag, (0, 0, 0), size, cells, states)
    out = Path(f"build/sgpk/{tag}.sgpk")
    out.parent.mkdir(parents=True, exist_ok=True)
    w.write(out)
    sgpk = out.stat().st_size
    base = litematic_baseline(states, size, cells)
    r = Reader(out)
    got = r.decode(0)
    same = got == {k: v for k, v in cells.items() if v}
    packs = len(r.packages)
    print(f"{tag:14s} cells={size[0]*size[1]*size[2]:>12,}  litematic≈{base:>10,}  "
          f"sgpk={sgpk:>10,}  ratio={base/max(sgpk,1):5.2f}x  packs={packs:>5}  roundtrip={'OK' if same else 'FAIL'}")
    return base, sgpk, packs, same


def selfcheck():
    states, cells = synth_build(64, 32, 64)
    saved = PACK_TARGET
    globals()["PACK_TARGET"] = 32 * 1024  # 强制多包
    try:
        w = Writer()
        w.add_structure("alpha", (0, 0, 0), (64, 32, 64), cells, states)
        w.add_structure("beta", (100, 0, 100), (64, 32, 64), cells, states)
        out = Path("build/sgpk/multi.sgpk")
        out.parent.mkdir(parents=True, exist_ok=True)
        info = w.write(out)
    finally:
        globals()["PACK_TARGET"] = saved
    r = Reader(out)
    assert len(r.structures) == 2, r.structures
    assert info["packs"] > 1, info
    expected = {k: v for k, v in cells.items() if v}
    for i in (0, 1):
        assert r.decode(i) == expected, f"structure {i} mismatch"
    data = bytearray(out.read_bytes())
    data[-1] ^= 0xFF
    bad = out.with_name("corrupt.sgpk")
    bad.write_bytes(data)
    try:
        Reader(bad)
    except ValueError as e:
        assert "checksum" in str(e), e
    else:
        raise SystemExit("corruption not detected")
    trunc = out.with_name("truncated.sgpk")
    trunc.write_bytes(out.read_bytes()[:100])
    try:
        Reader(trunc)
    except (ValueError, struct.error):
        pass
    else:
        raise SystemExit("truncation not detected")
    print("SELFCHECK OK: 2 structures / multi-pack / CRC / truncation")


def main():
    cases = [
        ("terrain", *synth_terrain(128, 64, 128), (128, 64, 128)),
        ("build", *synth_build(256, 64, 256), (256, 64, 256)),
        ("random200", *synth_random(64, 64, 64), (64, 64, 64)),
        ("detail", *synth_detail(128, 64, 128), (128, 64, 128)),
        ("huge8m", *synth_terrain(320, 96, 288), (320, 96, 288)),
    ]
    ok = True
    for name, states, cells, size in cases:
        *_, same = benchmark(name, states, size, cells)
        ok &= same
    selfcheck()
    print("ALL ROUNDTRIP OK" if ok else "ROUNDTRIP FAILED")


if __name__ == "__main__":
    main()
