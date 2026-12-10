"""SGPK 纯 Python 参考解析器（不依赖 C++/FFI）。

格式版本 1.1：区块记录带裁剪尺寸；结构可选用「整条位打包」模式（flags bit0）。
用标准库只做 raw deflate 解压与 CRC32，其余按 docs/sgpk-format.md 实现。

    python -B tools/sgpk-lib/reference/python/sgpk_reader.py tools/sgpk-lib/conformance
"""

from __future__ import annotations


import json
import struct
import sys
import zlib
from pathlib import Path

from sgpk_sections import parse_editions, parse_items

MAGIC = b"SGPK"
HEADER = struct.Struct("<4sHHIIQIIQQII8x")
SECTION = struct.Struct("<IIQQQII")
SEC_MANIFEST, SEC_PALETTE, SEC_PACK = 1, 2, 4
SEC_EDITION, SEC_ITEMS = 8, 9
MODE_UNIFORM, MODE_BITPACK, MODE_RLE, MODE_COLUMNS, MODE_REF, MODE_FLAT = 0, 1, 2, 3, 4, 5
MODE_SPARSE, MODE_GLOBAL = 6, 7


def crc32(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def varint(buf: bytes, pos: int) -> tuple[int, int]:
    value = shift = 0
    while True:
        byte = buf[pos]
        pos += 1
        value |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return value, pos
        shift += 7


def u16(buf: bytes, pos: int) -> tuple[int, int]:
    return struct.unpack_from("<H", buf, pos)[0], pos + 2


def short_string(buf: bytes, pos: int) -> tuple[str, int]:
    length, pos = u16(buf, pos)
    return buf[pos:pos + length].decode("utf-8"), pos + length


def floor16(value: int) -> int:
    return value // 16


class Reader:
    def __init__(self, path: Path):
        self.data = Path(path).read_bytes()
        (magic, major, _minor, header_size, _flags, file_size, section_count, _r0,
         _manifest_offset, _manifest_size, header_crc, _r1) = HEADER.unpack_from(self.data, 0)
        # 向后/向前兼容：只拒绝不同的主版本；次版本只做信息，新增段应被忽略。
        if magic != MAGIC or major != 1:
            raise ValueError("not a supported SGPK file")
        if header_size != 64 or file_size != len(self.data):
            raise ValueError("truncated SGPK file")
        head = bytearray(self.data[:60])
        head[48:52] = b"\x00\x00\x00\x00"
        if crc32(bytes(head)) != header_crc:
            raise ValueError("header checksum mismatch")

        self.packs: list[bytes] = []
        manifest = palette = edition_raw = items_raw = None
        for index in range(section_count):
            (stype, _flags, offset, stored, raw, checksum, _r) = SECTION.unpack_from(
                self.data, 64 + index * 40)
            blob = self.data[offset:offset + stored]
            if len(blob) != stored or crc32(blob) != checksum:
                raise ValueError(f"section {index} checksum mismatch")
            decoded = zlib.decompress(blob, -15)
            if len(decoded) != raw:
                raise ValueError(f"section {index} size mismatch")
            if stype == SEC_MANIFEST:
                manifest = decoded
            elif stype == SEC_PALETTE:
                palette = decoded
            elif stype == SEC_PACK:
                self.packs.append(decoded)
            elif stype == SEC_EDITION:
                edition_raw = decoded
            elif stype == SEC_ITEMS:
                items_raw = decoded
        if manifest is None or palette is None:
            raise ValueError("missing manifest or palette section")
        self.palettes = self._parse_palette(palette)
        self.structures = self._parse_manifest(manifest)
        if len(self.palettes) != len(self.structures):
            raise ValueError("palette/structure count mismatch")
        if edition_raw is not None:
            parse_editions(self.structures, edition_raw)
        if items_raw is not None:
            parse_items(self.structures, items_raw)

    def _parse_palette(self, buf: bytes) -> list[list[dict]]:
        pos = 0
        previous = b""
        out: list[list[dict]] = []
        while pos < len(buf):
            count, = struct.unpack_from("<I", buf, pos)
            pos += 4
            items = []
            for _ in range(count):
                common, pos = varint(buf, pos)
                suffix, pos = varint(buf, pos)
                entry = previous[:common] + buf[pos:pos + suffix]
                pos += suffix
                cursor = 0
                name, cursor = short_string(entry, cursor)
                state_count, cursor = u16(entry, cursor)
                states = []
                for _ in range(state_count):
                    key, cursor = short_string(entry, cursor)
                    state_type = entry[cursor]
                    cursor += 1
                    value, cursor = short_string(entry, cursor)
                    states.append({"key": key, "value": value, "type": state_type})
                if cursor != len(entry):
                    raise ValueError("palette entry trailing bytes")
                items.append({"name": name, "states": states})
                previous = entry
            out.append(items)
        return out

    def _parse_manifest(self, buf: bytes) -> list[dict]:
        major, _minor, count = struct.unpack_from("<HHH", buf, 0)
        if major != 1:
            raise ValueError("manifest version mismatch")
        pos = 6
        out = []
        for _ in range(count):
            name, pos = short_string(buf, pos)
            min_xyz = struct.unpack_from("<iii", buf, pos)
            pos += 12
            size = struct.unpack_from("<iii", buf, pos)
            pos += 12
            cells, = struct.unpack_from("<Q", buf, pos)
            pos += 8
            flags = buf[pos]
            pos += 1
            chunk_count, = struct.unpack_from("<I", buf, pos)
            pos += 4
            entry = {"name": name, "min": min_xyz, "size": size, "cells": cells,
                     "flags": flags, "flat": None, "chunks": [],
                     "edition": 0, "edition_version": 0, "source_pack": "", "containers": []}
            if flags & 1:
                pack_delta, pos = varint(buf, pos)
                offset, pos = varint(buf, pos)
                entry["flat"] = (pack_delta, offset)
                out.append(entry)
                continue
            cx0, cy0, cz0 = (floor16(v) for v in min_xyz)
            cx1 = floor16(min_xyz[0] + size[0] - 1)
            cy1 = floor16(min_xyz[1] + size[1] - 1)
            cz1 = floor16(min_xyz[2] + size[2] - 1)
            gx, gy, gz = cx1 - cx0 + 1, cy1 - cy0 + 1, cz1 - cz0 + 1
            bits = gx * gy * gz
            bitmap = buf[pos:pos + (bits + 7) // 8]
            pos += (bits + 7) // 8
            previous_pack = previous_off = 0
            for bit in range(bits):
                if not (bitmap[bit >> 3] >> (bit & 7)) & 1:
                    continue
                pack_delta, pos = varint(buf, pos)
                offset, pos = varint(buf, pos)
                pack_id = previous_pack + pack_delta
                resolved = previous_off + offset if not pack_delta else offset
                rest = bit // gx
                cx = cx0 + bit % gx
                cz = cz0 + rest % gz
                cy = cy0 + rest // gz
                entry["chunks"].append((cx, cy, cz, pack_id, resolved))
                previous_pack, previous_off = pack_id, resolved
            if len(entry["chunks"]) != chunk_count:
                raise ValueError("chunk count mismatch")
            out.append(entry)
        if pos != len(buf):
            raise ValueError("manifest trailing bytes")
        return out

    def _body_offset(self, pack_id: int, offset: int) -> tuple[bytes, int]:
        pack = self.packs[pack_id]
        if pack[offset] == MODE_REF:
            target, _ = varint(pack, offset + 1)
            offset = target
        return pack, offset

    def _decode_chunk(self, pack_id: int, offset: int) -> tuple[list[int], int, int, int]:
        pack, pos = self._body_offset(pack_id, offset)
        mode = pack[pos]
        dx, dy, dz = pack[pos + 1], pack[pos + 2], pack[pos + 3]
        pos += 4
        cells = dx * dy * dz
        out = [0] * cells
        if mode == MODE_UNIFORM:
            value, = struct.unpack_from("<I", pack, pos)
            return [value] * cells, dx, dy, dz
        if mode == MODE_SPARSE:
            count, pos = u16(pack, pos)
            for _ in range(count):
                index, pos = varint(pack, pos)
                value, pos = varint(pack, pos)
                out[index] = value
            return out, dx, dy, dz
        if mode == MODE_GLOBAL:
            width = pack[pos]
            pos += 1
            acc = bits = 0
            for i in range(cells):
                while bits < width:
                    acc |= pack[pos] << bits
                    pos += 1
                    bits += 8
                out[i] = acc & ((1 << width) - 1)
                acc >>= width
                bits -= width
            return out, dx, dy, dz
        count, pos = u16(pack, pos)
        table = []
        for _ in range(count):
            value, pos = varint(pack, pos)
            table.append(value)
        if mode == MODE_BITPACK:
            width = pack[pos]
            pos += 1
            acc = bits = 0
            for i in range(cells):
                while bits < width:
                    acc |= pack[pos] << bits
                    pos += 1
                    bits += 8
                out[i] = table[acc & ((1 << width) - 1)]
                acc >>= width
                bits -= width
            return out, dx, dy, dz
        if mode == MODE_RLE:
            index = 0
            while index < cells:
                run, pos = varint(pack, pos)
                local, pos = varint(pack, pos)
                for _ in range(run):
                    out[index] = table[local]
                    index += 1
            return out, dx, dy, dz
        if mode == MODE_COLUMNS:
            for z in range(dz):
                for x in range(dx):
                    y = 0
                    while y < dy:
                        run, pos = varint(pack, pos)
                        local, pos = varint(pack, pos)
                        for k in range(run):
                            out[((y + k) * dz + z) * dx + x] = table[local]
                        y += run
            return out, dx, dy, dz
        raise ValueError(f"unknown chunk mode {mode}")

    def _decode_flat(self, entry: dict, volume: int) -> list[int]:
        pack_delta, offset = entry["flat"]
        pack, pos = self._body_offset(pack_delta, offset)
        if pack[pos] != MODE_FLAT:
            raise ValueError("flat record expected")
        width = pack[pos + 1]
        pos += 2
        grid = [-1] * volume
        acc = bits = 0
        for i in range(volume):
            while bits < width:
                acc |= pack[pos] << bits
                pos += 1
                bits += 8
            value = acc & ((1 << width) - 1)
            grid[i] = -1 if value == 0 else value
            acc >>= width
            bits -= width
        return grid

    def decode_grid(self, index: int) -> list[int]:
        entry = self.structures[index]
        min_xyz, size = entry["min"], entry["size"]
        volume = size[0] * size[1] * size[2]
        if entry["flags"] & 1:
            return self._decode_flat(entry, volume)
        grid = [-1] * volume
        for cx, cy, cz, pack_id, offset in entry["chunks"]:
            ids, dx, dy, dz = self._decode_chunk(pack_id, offset)
            base_x = cx * 16 - min_xyz[0]
            base_y = cy * 16 - min_xyz[1]
            base_z = cz * 16 - min_xyz[2]
            xs, ys, zs = max(0, -base_x), max(0, -base_y), max(0, -base_z)
            cell = 0
            for y in range(ys, ys + dy):
                for z in range(zs, zs + dz):
                    for x in range(xs, xs + dx):
                        value = ids[cell]
                        cell += 1
                        if value == 0:
                            continue
                        wx, wy, wz = base_x + x, base_y + y, base_z + z
                        if not (0 <= wx < size[0] and 0 <= wy < size[1] and 0 <= wz < size[2]):
                            raise ValueError("chunk out of structure bounds")
                        grid[wx * size[1] * size[2] + wy * size[2] + wz] = value
        return grid


def fnv_grid(grid: list[int]) -> int:
    value = 1469598103934665603
    for cell in grid:
        raw = cell & 0xFFFFFFFF
        for shift in (0, 8, 16, 24):
            value ^= (raw >> shift) & 0xFF
            value = (value * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return value


def _resolve_target(raw: str) -> Path:
    path = Path(raw)
    return path / "sample.sgpk" if path.is_dir() else path


def main() -> int:
    raw = sys.argv[1] if len(sys.argv) > 1 else "examples/sample.sgpk"
    target = _resolve_target(raw)
    reader = Reader(target)
    expected_path = target.parent / "expected.json"
    failures = 0
    if expected_path.exists():
        expected = json.loads(expected_path.read_text(encoding="utf-8"))
        if len(reader.structures) != len(expected["structures"]):
            print("[FAIL] structure count")
            return 1
        for index, want in enumerate(expected["structures"]):
            actual = reader.structures[index]
            for key in ("name", "cells"):
                if actual[key] != want[key]:
                    print(f"[FAIL] structure {index} {key}")
                    failures += 1
            for key in ("min", "size"):
                if list(actual[key]) != list(want[key]):
                    print(f"[FAIL] structure {index} {key}")
                    failures += 1
            palette = reader.palettes[index]
            if len(palette) != len(want["palette"]):
                print(f"[FAIL] structure {index} palette count")
                failures += 1
                continue
            for p, item in enumerate(palette):
                if item["name"] != want["palette"][p]["name"] or item["states"] != want["palette"][p]["states"]:
                    print(f"[FAIL] structure {index} palette {p}")
                    failures += 1
            grid = reader.decode_grid(index)
            if fnv_grid(grid) != int(want["grid_fnv1a64"], 16):
                print(f"[FAIL] structure {index} grid hash")
                failures += 1
            else:
                print(f"[ok] {actual['name']}: grid hash matches")
    else:
        # 没有 expected.json 时只做读取演示：打印结构与网格哈希。
        for index, actual in enumerate(reader.structures):
            grid = reader.decode_grid(index)
            print(f"[ok] {actual['name']}: {actual['size'][0]}x{actual['size'][1]}x{actual['size'][2]}, "
                  f"palette={len(reader.palettes[index])}, fnv=0x{fnv_grid(grid):016x}")
    if failures:
        print(f"[FAIL] {failures} checks failed")
        return 1
    print("[ok] Python reference reader passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
