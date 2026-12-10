"""SGPK 纯 Python 写入器（与 sgpk_reader.py 配套，无第三方依赖）。

用法：
    python -B reference/python/sgpk_writer.py <in.sgpk> <out.sgpk>
    # 读入 in.sgpk，按同一语义重新写一份 out.sgpk（跨语言写入测试）

也可当库用：
    from sgpk_writer import write_sgpk
    write_sgpk(path, [{
        "name": "demo", "min": [0,0,0], "size": [8,4,6],
        "palette": [{"name": "minecraft:air", "states": []}, ...],
        "grid": [...],                # x*sizeY*sizeZ + y*sizeZ + z，-1 = 默认
        "liquids": [(cell, palette_id)], "block_entities": [(cell, nbt_bytes)],
    }])
"""

from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path

MAGIC = b"SGPK"
HEADER_SIZE, SECTION_SIZE, CHUNK = 64, 40, 16
_dims = (0, 0, 0)
AIR_NAMES = {"minecraft:air", "minecraft:cave_air", "minecraft:void_air", "minecraft:structure_void"}


def crc32(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def put_varint(out: bytearray, value: int) -> None:
    while True:
        byte = value & 0x7F
        value >>= 7
        out.append(byte | 0x80 if value else byte)
        if not value:
            return


def put_u16(out: bytearray, value: int) -> None:
    out += struct.pack("<H", value & 0xFFFF)


def put_u32(out: bytearray, value: int) -> None:
    out += struct.pack("<I", value & 0xFFFFFFFF)


def put_u64(out: bytearray, value: int) -> None:
    out += struct.pack("<Q", value & 0xFFFFFFFFFFFFFFFF)


def put_short_string(out: bytearray, text: str) -> None:
    raw = text.encode("utf-8")
    put_u16(out, len(raw))
    out += raw


def deflate_raw(data: bytes) -> bytes:
    compressor = zlib.compressobj(9, zlib.DEFLATED, -15)
    return compressor.compress(data) + compressor.flush()


def floor16(value: int) -> int:
    return value // 16


def _is_air(name: str) -> bool:
    return name in AIR_NAMES


def _normalize(structure: dict) -> dict:
    palette = [dict(item) for item in structure["palette"]]
    if not palette:
        raise ValueError("调色板为空")
    size = list(structure["size"])
    volume = size[0] * size[1] * size[2]
    grid = list(structure.get("grid") or [-1] * volume)
    if len(grid) != volume:
        raise ValueError("网格长度与 size 不符")
    air_index = next((i for i, item in enumerate(palette) if _is_air(item["name"])), 0)
    remap = [0] * len(palette)
    ordered = [palette[air_index]]
    for i, item in enumerate(palette):
        if i == air_index:
            continue
        remap[i] = len(ordered)
        ordered.append(item)
    normalized = []
    for value in grid:
        if value < 0 or value >= len(palette):
            normalized.append(-1)
        elif value == air_index:
            normalized.append(-1)
        else:
            normalized.append(remap[value])
    containers = []
    for container in structure.get("containers") or []:
        cell = int(container.get("cell", 0))
        if cell < 0 or cell >= volume:
            raise ValueError("容器下标越界")
        items = []
        for item in container.get("items") or []:
            item_id = str(item.get("id", ""))
            if not item_id:
                raise ValueError("物品 id 为空")
            data = bytes(item.get("data") or b"")
            items.append({"slot": int(item.get("slot", 0)), "id": item_id,
                          "count": int(item.get("count", 0)),
                          "damage": int(item.get("damage", 0xFFFF)) & 0xFFFF,
                          "data": data})
        containers.append({"cell": cell, "items": items})
    return {"name": structure.get("name", "structure"), "min": list(structure["min"]),
            "size": size, "palette": ordered, "grid": normalized,
            "liquids": list(structure.get("liquids") or []),
            "block_entities": list(structure.get("block_entities") or []),
            "edition": int(structure.get("edition", 0)) & 0xFF,
            "edition_version": int(structure.get("edition_version", 0)) & 0xFFFFFFFF,
            "source_pack": str(structure.get("source_pack", "")),
            "containers": containers}


def _palette_entry(item: dict) -> bytes:
    out = bytearray()
    put_short_string(out, item["name"])
    states = item.get("states") or []
    put_u16(out, len(states))
    for state in states:
        put_short_string(out, state["key"])
        out.append(int(state.get("type", 3)) & 0xFF)
        put_short_string(out, state["value"])
    return bytes(out)


def _encode_chunk(ids: list[int]) -> tuple[bytes, int]:
    """返回 (记录字节, 未压缩大小)；始终用 mode 1/0（位打包/均匀）。"""
    out = bytearray()
    unique = {}
    local = []
    for value in ids:
        if value not in unique:
            unique[value] = len(unique)
        local.append(unique[value])
    uniform = len(unique) == 1
    out.append(0 if uniform else 1)
    out += struct.pack("<BBB", *_dims)
    if uniform:
        put_u32(out, next(iter(unique)))
    else:
        table = list(unique.keys())
        put_u16(out, len(table))
        for value in table:
            put_varint(out, value)
        width = 1
        while (1 << width) < len(table):
            width += 1
        out.append(width)
        acc = bits = 0
        for value in local:
            acc |= value << bits
            bits += width
            while bits >= 8:
                out.append(acc & 0xFF)
                acc >>= 8
                bits -= 8
        if bits:
            out.append(acc & 0xFF)
    return bytes(out), len(ids)


def write_sgpk(path: str | Path, structures: list[dict], pack_target: int = 1 << 20) -> int:
    global _dims
    normalized = [_normalize(item) for item in structures]
    packs: list[bytearray] = [bytearray()]
    pack_sizes = [0]
    manifests = []

    for structure in normalized:
        sx, sy, sz = structure["size"]
        minx, miny, minz = structure["min"]
        cx0, cy0, cz0 = floor16(minx), floor16(miny), floor16(minz)
        cx1, cy1, cz1 = floor16(minx + sx - 1), floor16(miny + sy - 1), floor16(minz + sz - 1)
        gx, gy, gz = cx1 - cx0 + 1, cy1 - cy0 + 1, cz1 - cz0 + 1
        bits = gx * gy * gz
        bitmap = bytearray((bits + 7) // 8)
        refs: list[tuple[int, int, int]] = []
        cells = 0
        for cy in range(cy0, cy1 + 1):
            for cz in range(cz0, cz1 + 1):
                for cx in range(cx0, cx1 + 1):
                    base_x = cx * CHUNK - minx
                    base_y = cy * CHUNK - miny
                    base_z = cz * CHUNK - minz
                    xs, xe = max(0, -base_x), min(CHUNK, sx - base_x)
                    ys, ye = max(0, -base_y), min(CHUNK, sy - base_y)
                    zs, ze = max(0, -base_z), min(CHUNK, sz - base_z)
                    if xs >= xe or ys >= ye or zs >= ze:
                        continue
                    ids = []
                    for y in range(ys, ye):
                        for z in range(zs, ze):
                            for x in range(xs, xe):
                                value = structure["grid"][(base_x + x) * sy * sz
                                                          + (base_y + y) * sz + (base_z + z)]
                                if value >= 0:
                                    cells += 1
                                ids.append(0 if value < 0 else value)
                    _dims = (xe - xs, ye - ys, ze - zs)
                    body, _ = _encode_chunk(ids)
                    if pack_sizes[-1] + len(body) > pack_target and pack_sizes[-1] > 0:
                        packs.append(bytearray())
                        pack_sizes.append(0)
                    bit = (cy - cy0) * gz * gx + (cz - cz0) * gx + (cx - cx0)
                    bitmap[bit >> 3] |= 1 << (bit & 7)
                    refs.append((len(packs) - 1, pack_sizes[-1], bit))
                    packs[-1] += body
                    pack_sizes[-1] += len(body)
        for pack_index, _, _ in refs:
            pass
        manifests.append({"structure": structure, "bitmap": bitmap, "refs": refs, "cells": cells,
                          "gx": gx, "gy": gy, "gz": gz})

    # 打包清单（按位顺序）
    manifest = bytearray()
    put_u16(manifest, 1)
    put_u16(manifest, 1)
    put_u16(manifest, len(normalized))
    for entry, structure in zip(manifests, normalized):
        put_short_string(manifest, structure["name"])
        for value in structure["min"]:
            manifest += struct.pack("<i", value)
        for value in structure["size"]:
            manifest += struct.pack("<i", value)
        put_u64(manifest, entry["cells"])
        manifest.append(0)  # flags: 分块
        put_u32(manifest, len(entry["refs"]))
        manifest += entry["bitmap"]
        previous_pack = previous_offset = 0
        for pack_index, offset, _ in entry["refs"]:
            if pack_index == previous_pack:
                put_varint(manifest, 0)
                put_varint(manifest, offset - previous_offset)
            else:
                put_varint(manifest, pack_index - previous_pack)
                put_varint(manifest, offset)
            previous_pack, previous_offset = pack_index, offset

    # 调色板段
    palette_raw = bytearray()
    for structure in normalized:
        put_u32(palette_raw, len(structure["palette"]))
        previous = b""
        for item in structure["palette"]:
            data = _palette_entry(item)
            common = 0
            while common < len(previous) and common < len(data) and previous[common] == data[common]:
                common += 1
            put_varint(palette_raw, common)
            put_varint(palette_raw, len(data) - common)
            palette_raw += data[common:]
            previous = data

    liquid_raw = bytearray()
    entity_raw = bytearray()
    any_liquid = any(item["liquids"] for item in normalized)
    any_entity = any(item["block_entities"] for item in normalized)
    for structure in normalized:
        put_u32(liquid_raw, len(structure["liquids"]))
        for cell, palette_id in structure["liquids"]:
            put_varint(liquid_raw, cell)
            put_varint(liquid_raw, palette_id)
        put_u32(entity_raw, len(structure["block_entities"]))
        for cell, nbt in structure["block_entities"]:
            put_varint(entity_raw, cell)
            put_varint(entity_raw, len(nbt))
            entity_raw += nbt

    # 1.2：版本方言与容器物品
    edition_raw = bytearray()
    any_edition = any(item["edition"] != 0 or item["edition_version"] != 0 or item["source_pack"]
                      for item in normalized)
    if any_edition:
        for item in normalized:
            edition_raw.append(item["edition"])
            flags = (1 if item["edition_version"] != 0 else 0) | (2 if item["source_pack"] else 0)
            edition_raw.append(flags)
            if flags & 1:
                put_u32(edition_raw, item["edition_version"])
            if flags & 2:
                put_short_string(edition_raw, item["source_pack"])
    items_raw = bytearray()
    any_items = any(item["containers"] for item in normalized)
    if any_items:
        for item in normalized:
            put_u32(items_raw, len(item["containers"]))
            for container in item["containers"]:
                put_varint(items_raw, container["cell"])
                put_u32(items_raw, len(container["items"]))
                for container_item in container["items"]:
                    put_varint(items_raw, container_item["slot"])
                    put_short_string(items_raw, container_item["id"])
                    put_u16(items_raw, container_item["count"])
                    put_u16(items_raw, container_item["damage"])
                    put_varint(items_raw, len(container_item["data"]))
                    items_raw += container_item["data"]

    sections = [(1, bytes(manifest)), (2, bytes(palette_raw))]
    if any_liquid:
        sections.append((6, bytes(liquid_raw)))
    if any_entity:
        sections.append((7, bytes(entity_raw)))
    if any_edition:
        sections.append((8, bytes(edition_raw)))
    if any_items:
        sections.append((9, bytes(items_raw)))
    for pack in packs:
        sections.append((4, bytes(pack)))

    table_size = len(sections) * SECTION_SIZE
    offset = HEADER_SIZE + table_size
    stored_entries = []
    for section_type, raw in sections:
        stored = deflate_raw(raw)
        stored_entries.append((section_type, len(raw), stored))
        offset += len(stored)
    total_size = offset

    header = bytearray(HEADER_SIZE)
    header[0:4] = MAGIC
    struct.pack_into("<HHIIQII", header, 4, 1, 1, HEADER_SIZE, 0, total_size, len(sections), 0)
    struct.pack_into("<QQ", header, 32, HEADER_SIZE + table_size, len(manifest))
    crc_buffer = bytearray(header)
    struct.pack_into("<I", crc_buffer, 48, 0)
    struct.pack_into("<I", header, 48, crc32(bytes(crc_buffer[:60])))

    out = bytearray(header)
    data_offset = HEADER_SIZE + table_size
    for section_type, raw_size, stored in stored_entries:
        entry = bytearray(SECTION_SIZE)
        struct.pack_into("<IIQQQII", entry, 0, section_type, 0, data_offset, len(stored),
                         raw_size, crc32(stored), 0)
        out += entry
        data_offset += len(stored)
    for _, _, stored in stored_entries:
        out += stored
    Path(path).write_bytes(bytes(out))
    return len(out)


def main() -> int:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from sgpk_reader import Reader  # noqa: E402  (同目录参考解析器)

    if len(sys.argv) != 3:
        print("usage: sgpk_writer.py <in.sgpk> <out.sgpk>")
        return 2
    source, target = sys.argv[1], sys.argv[2]
    reader = Reader(Path(source))
    structures = []
    for index, info in enumerate(reader.structures):
        palette = reader.palettes[index]
        structures.append({
            "name": info["name"], "min": list(info["min"]), "size": list(info["size"]),
            "palette": [{"name": item["name"], "states": item["states"]} for item in palette],
            "grid": list(reader.decode_grid(index)),
            "edition": info.get("edition", 0),
            "edition_version": info.get("edition_version", 0),
            "source_pack": info.get("source_pack", ""),
            "containers": info.get("containers", []),
            "liquids": [(entry.cell, entry.palette_id) for entry in _liquids(reader, index)],
            "block_entities": [(entry.cell, entry.nbt) for entry in _entities(reader, index)],
        })
    size = write_sgpk(target, structures)
    print(f"wrote {target}: {size} B, {len(structures)} structure(s)")
    return 0


def _liquids(reader, index):
    # 参考解析器当前不暴露附加层 getter；没有就返回空。
    getter = getattr(reader, "liquids", None)
    if getter is None:
        return []
    return getter(index)


def _entities(reader, index):
    getter = getattr(reader, "block_entities", None)
    if getter is None:
        return []
    return getter(index)


if __name__ == "__main__":
    raise SystemExit(main())
