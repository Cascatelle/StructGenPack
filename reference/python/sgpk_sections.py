"""SGPK 参考读取器的 1.2 扩展段解析（edition / items）。"""

from __future__ import annotations

import struct


def varint(buf: bytes, pos: int) -> tuple[int, int]:
    value = shift = 0
    while True:
        byte = buf[pos]
        pos += 1
        value |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return value, pos
        shift += 7


def short_string(buf: bytes, pos: int) -> tuple[str, int]:
    length, = struct.unpack_from("<H", buf, pos)
    pos += 2
    return buf[pos:pos + length].decode("utf-8"), pos + length


def parse_editions(structures: list[dict], buf: bytes) -> None:
    pos = 0
    for entry in structures:
        edition = buf[pos]
        flags = buf[pos + 1]
        pos += 2
        entry["edition"] = edition
        if flags & 1:
            entry["edition_version"], = struct.unpack_from("<I", buf, pos)
            pos += 4
        if flags & 2:
            entry["source_pack"], pos = short_string(buf, pos)
    if pos != len(buf):
        raise ValueError("edition section trailing bytes")

def parse_items(structures: list[dict], buf: bytes) -> None:
    pos = 0
    for entry in structures:
        count, = struct.unpack_from("<I", buf, pos)
        pos += 4
        volume = entry["size"][0] * entry["size"][1] * entry["size"][2]
        containers = []
        for _ in range(count):
            cell, pos = varint(buf, pos)
            item_count, = struct.unpack_from("<I", buf, pos)
            pos += 4
            if cell >= volume:
                raise ValueError("container cell out of range")
            items = []
            for _ in range(item_count):
                slot, pos = varint(buf, pos)
                item_id, pos = short_string(buf, pos)
                item_n, = struct.unpack_from("<H", buf, pos)
                pos += 2
                damage, = struct.unpack_from("<H", buf, pos)
                pos += 2
                data_len, pos = varint(buf, pos)
                data = buf[pos:pos + data_len]
                pos += data_len
                items.append({"slot": slot, "id": item_id, "count": item_n,
                              "damage": damage, "data": data})
            containers.append({"cell": cell, "items": items})
        entry["containers"] = containers
    if pos != len(buf):
        raise ValueError("items section trailing bytes")

