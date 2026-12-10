// SGPK 纯 JS 写入器（Node，无第三方依赖），与 reference/js/sgpk.mjs 配套。
//
//   node reference/js/sgpk_writer.mjs <in.sgpk> <out.sgpk>
//
// 或当库用：
//   import { writeSgpk } from "./sgpk_writer.mjs";
//   writeSgpk(path, [{ name, min, size, palette, grid, liquids, blockEntities }]);

import fs from "node:fs";
import zlib from "node:zlib";
import path from "node:path";
import { Reader } from "./sgpk.mjs";

const HEADER_SIZE = 64;
const SECTION_SIZE = 40;
const CHUNK = 16;
const AIR = new Set(["minecraft:air", "minecraft:cave_air", "minecraft:void_air", "minecraft:structure_void"]);

const crcTable = new Uint32Array(256);
for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    crcTable[n] = c >>> 0;
}

function crc32(buf) {
    let c = 0xffffffff;
    for (const byte of buf) c = crcTable[(c ^ byte) & 0xff] ^ (c >>> 8);
    return (c ^ 0xffffffff) >>> 0;
}

function varint(value) {
    const out = [];
    let v = value >>> 0;
    for (;;) {
        const byte = v & 0x7f;
        v >>>= 7;
        out.push(v ? byte | 0x80 : byte);
        if (!v) return out;
    }
}

function u16(out, value) { out.push(value & 0xff, (value >> 8) & 0xff); }
function u32(out, value) { for (let i = 0; i < 4; i++) out.push((value >>> (i * 8)) & 0xff); }
function u64(out, value) {
    let v = BigInt(value);
    for (let i = 0; i < 8; i++) { out.push(Number(v & 0xffn)); v >>= 8n; }
}
function shortString(out, text) {
    const raw = Buffer.from(text, "utf8");
    u16(out, raw.length);
    for (const byte of raw) out.push(byte);
}

function floor16(v) { return Math.floor(v / 16); }

function normalize(structure) {
    const palette = structure.palette.map((item) => ({ name: item.name, states: item.states ?? [] }));
    if (palette.length === 0) throw new Error("调色板为空");
    const size = [...structure.size];
    const volume = size[0] * size[1] * size[2];
    const source = structure.grid ?? new Array(volume).fill(-1);
    if (source.length !== volume) throw new Error("网格长度与 size 不符");
    let airIndex = palette.findIndex((item) => AIR.has(item.name));
    if (airIndex < 0) airIndex = 0;
    const remap = new Array(palette.length).fill(0);
    const ordered = [palette[airIndex]];
    for (let i = 0; i < palette.length; i++) {
        if (i === airIndex) continue;
        remap[i] = ordered.length;
        ordered.push(palette[i]);
    }
    const grid = new Int32Array(volume).fill(-1);
    for (let i = 0; i < volume; i++) {
        const value = source[i];
        if (value >= 0 && value < palette.length && value !== airIndex) grid[i] = remap[value];
    }
    const containers = (structure.containers ?? []).map((container) => {
        const cell = Number(container.cell ?? 0);
        if (cell < 0 || cell >= volume) throw new Error("容器下标越界");
        const items = (container.items ?? []).map((item) => {
            const id = String(item.id ?? "");
            if (!id) throw new Error("物品 id 为空");
            return {
                slot: Number(item.slot ?? 0),
                id,
                count: Number(item.count ?? 0) & 0xffff,
                damage: Number(item.damage ?? 0xffff) & 0xffff,
                data: Buffer.from(item.data ?? []),
            };
        });
        return { cell, items };
    });
    return {
        name: structure.name ?? "structure",
        min: [...structure.min],
        size,
        palette: ordered,
        grid,
        liquids: structure.liquids ?? [],
        blockEntities: structure.blockEntities ?? [],
        edition: Number(structure.edition ?? 0) & 0xff,
        editionVersion: Number(structure.editionVersion ?? 0) >>> 0,
        sourcePack: String(structure.sourcePack ?? ""),
        containers,
    };
}

function paletteEntry(item) {
    const out = [];
    shortString(out, item.name);
    u16(out, item.states.length);
    for (const state of item.states) {
        shortString(out, state.key);
        out.push((state.type ?? 3) & 0xff);
        shortString(out, state.value);
    }
    return Buffer.from(out);
}

function encodeChunk(ids, dims) {
    const out = [];
    const unique = new Map();
    const local = [];
    for (const value of ids) {
        if (!unique.has(value)) unique.set(value, unique.size);
        local.push(unique.get(value));
    }
    const uniform = unique.size === 1;
    out.push(uniform ? 0 : 1);
    out.push(dims[0], dims[1], dims[2]);
    if (uniform) {
        u32(out, [...unique.keys()][0]);
        return Buffer.from(out);
    }
    const table = [...unique.keys()];
    u16(out, table.length);
    for (const value of table) for (const byte of varint(value)) out.push(byte);
    let width = 1;
    while ((1 << width) < table.length) width++;
    out.push(width);
    let acc = 0, bits = 0;
    for (const value of local) {
        acc |= value << bits;
        bits += width;
        while (bits >= 8) { out.push(acc & 0xff); acc >>>= 8; bits -= 8; }
    }
    if (bits > 0) out.push(acc & 0xff);
    return Buffer.from(out);
}

export function writeSgpk(pathOrName, structures, packTarget = 1 << 20) {
    const normalized = structures.map(normalize);
    const packs = [[]];
    const packSize = [0];
    const manifests = [];

    for (const structure of normalized) {
        const [sx, sy, sz] = structure.size;
        const [minx, miny, minz] = structure.min;
        const cx0 = floor16(minx), cy0 = floor16(miny), cz0 = floor16(minz);
        const cx1 = floor16(minx + sx - 1), cy1 = floor16(miny + sy - 1), cz1 = floor16(minz + sz - 1);
        const gx = cx1 - cx0 + 1, gy = cy1 - cy0 + 1, gz = cz1 - cz0 + 1;
        const bits = gx * gy * gz;
        const bitmap = Buffer.alloc((bits + 7) >> 3);
        const refs = [];
        let cells = 0;
        for (let cy = cy0; cy <= cy1; cy++) {
            for (let cz = cz0; cz <= cz1; cz++) {
                for (let cx = cx0; cx <= cx1; cx++) {
                    const bx = cx * CHUNK - minx, by = cy * CHUNK - miny, bz = cz * CHUNK - minz;
                    const xs = Math.max(0, -bx), xe = Math.min(CHUNK, sx - bx);
                    const ys = Math.max(0, -by), ye = Math.min(CHUNK, sy - by);
                    const zs = Math.max(0, -bz), ze = Math.min(CHUNK, sz - bz);
                    if (xs >= xe || ys >= ye || zs >= ze) continue;
                    const ids = [];
                    for (let y = ys; y < ye; y++) {
                        for (let z = zs; z < ze; z++) {
                            for (let x = xs; x < xe; x++) {
                                const value = structure.grid[(bx + x) * sy * sz + (by + y) * sz + (bz + z)];
                                if (value >= 0) cells++;
                                ids.push(value < 0 ? 0 : value);
                            }
                        }
                    }
                    const body = encodeChunk(ids, [xe - xs, ye - ys, ze - zs]);
                    let packIndex = packs.length - 1;
                    if (packSize[packIndex] + body.length > packTarget && packSize[packIndex] > 0) {
                        packs.push([]);
                        packSize.push(0);
                        packIndex = packs.length - 1;
                    }
                    const bit = (cy - cy0) * gz * gx + (cz - cz0) * gx + (cx - cx0);
                    bitmap[bit >> 3] |= 1 << (bit & 7);
                    refs.push([packIndex, packSize[packIndex], bit]);
                    for (const byte of body) packs[packIndex].push(byte);
                    packSize[packIndex] += body.length;
                }
            }
        }
        manifests.push({ bitmap, refs, cells });
    }

    const manifest = [];
    u16(manifest, 1); u16(manifest, 1); u16(manifest, normalized.length);
    for (let i = 0; i < normalized.length; i++) {
        const structure = normalized[i];
        const entry = manifests[i];
        shortString(manifest, structure.name);
        for (const value of structure.min) { const b = Buffer.alloc(4); b.writeInt32LE(value); for (const byte of b) manifest.push(byte); }
        for (const value of structure.size) { const b = Buffer.alloc(4); b.writeInt32LE(value); for (const byte of b) manifest.push(byte); }
        u64(manifest, entry.cells);
        manifest.push(0);
        u32(manifest, entry.refs.length);
        for (const byte of entry.bitmap) manifest.push(byte);
        let prevPack = 0, prevOffset = 0;
        for (const [packIndex, offset] of entry.refs) {
            if (packIndex === prevPack) { for (const byte of varint(0)) manifest.push(byte); for (const byte of varint(offset - prevOffset)) manifest.push(byte); }
            else { for (const byte of varint(packIndex - prevPack)) manifest.push(byte); for (const byte of varint(offset)) manifest.push(byte); }
            prevPack = packIndex; prevOffset = offset;
        }
    }

    const paletteRaw = [];
    for (const structure of normalized) {
        u32(paletteRaw, structure.palette.length);
        let previous = Buffer.alloc(0);
        for (const item of structure.palette) {
            const data = paletteEntry(item);
            let common = 0;
            while (common < previous.length && common < data.length && previous[common] === data[common]) common++;
            for (const byte of varint(common)) paletteRaw.push(byte);
            for (const byte of varint(data.length - common)) paletteRaw.push(byte);
            for (const byte of data.subarray(common)) paletteRaw.push(byte);
            previous = data;
        }
    }

    const liquidRaw = [];
    const entityRaw = [];
    let anyLiquid = false, anyEntity = false;
    for (const structure of normalized) {
        u32(liquidRaw, structure.liquids.length);
        for (const entry of structure.liquids) {
            for (const byte of varint(entry[0])) liquidRaw.push(byte);
            for (const byte of varint(entry[1])) liquidRaw.push(byte);
            anyLiquid = true;
        }
        u32(entityRaw, structure.blockEntities.length);
        for (const entry of structure.blockEntities) {
            for (const byte of varint(entry[0])) entityRaw.push(byte);
            for (const byte of varint(entry[1].length)) entityRaw.push(byte);
            for (const byte of entry[1]) entityRaw.push(byte);
            anyEntity = true;
        }
    }

    const editionRaw = [];
    const anyEdition = normalized.some((item) => item.edition !== 0 || item.editionVersion !== 0 || item.sourcePack);
    if (anyEdition) {
        for (const item of normalized) {
            editionRaw.push(item.edition);
            const flags = (item.editionVersion !== 0 ? 1 : 0) | (item.sourcePack ? 2 : 0);
            editionRaw.push(flags);
            if (flags & 1) u32(editionRaw, item.editionVersion);
            if (flags & 2) shortString(editionRaw, item.sourcePack);
        }
    }
    const itemsRaw = [];
    const anyItems = normalized.some((item) => item.containers.length > 0);
    if (anyItems) {
        for (const item of normalized) {
            u32(itemsRaw, item.containers.length);
            for (const container of item.containers) {
                for (const byte of varint(container.cell)) itemsRaw.push(byte);
                u32(itemsRaw, container.items.length);
                for (const containerItem of container.items) {
                    for (const byte of varint(containerItem.slot)) itemsRaw.push(byte);
                    shortString(itemsRaw, containerItem.id);
                    u16(itemsRaw, containerItem.count);
                    u16(itemsRaw, containerItem.damage);
                    for (const byte of varint(containerItem.data.length)) itemsRaw.push(byte);
                    for (const byte of containerItem.data) itemsRaw.push(byte);
                }
            }
        }
    }
    const sections = [
        [1, Buffer.from(manifest)],
        [2, Buffer.from(paletteRaw)],
    ];
    if (anyLiquid) sections.push([6, Buffer.from(liquidRaw)]);
    if (anyEntity) sections.push([7, Buffer.from(entityRaw)]);
    if (anyEdition) sections.push([8, Buffer.from(editionRaw)]);
    if (anyItems) sections.push([9, Buffer.from(itemsRaw)]);
    for (const pack of packs) sections.push([4, Buffer.from(pack)]);

    const stored = sections.map(([type, raw]) => {
        const blob = zlib.deflateRawSync(raw);
        return { type, rawSize: raw.length, blob, crc: crc32(blob) };
    });
    const tableSize = stored.length * SECTION_SIZE;
    let offset = HEADER_SIZE + tableSize;
    for (const section of stored) { section.offset = offset; offset += section.blob.length; }
    const totalSize = offset;

    const header = Buffer.alloc(HEADER_SIZE);
    header.write("SGPK", 0, "latin1");
    header.writeUInt16LE(1, 4);
    header.writeUInt16LE(1, 6);
    header.writeUInt32LE(HEADER_SIZE, 8);
    header.writeBigUInt64LE(BigInt(totalSize), 16);
    header.writeUInt32LE(stored.length, 24);
    header.writeBigUInt64LE(BigInt(HEADER_SIZE + tableSize), 32);
    header.writeBigUInt64LE(BigInt(manifest.length), 40);
    const headerCopy = Buffer.from(header.subarray(0, 60));
    headerCopy.writeUInt32LE(0, 48);
    header.writeUInt32LE(crc32(headerCopy), 48);

    const chunks = [header];
    for (const section of stored) {
        const entry = Buffer.alloc(SECTION_SIZE);
        entry.writeUInt32LE(section.type, 0);
        entry.writeBigUInt64LE(BigInt(section.offset), 8);
        entry.writeBigUInt64LE(BigInt(section.blob.length), 16);
        entry.writeBigUInt64LE(BigInt(section.rawSize), 24);
        entry.writeUInt32LE(section.crc, 32);
        chunks.push(entry);
    }
    for (const section of stored) chunks.push(section.blob);
    const file = Buffer.concat(chunks);
    fs.writeFileSync(pathOrName, file);
    return file.length;
}

function main() {
    if (process.argv.length !== 4) {
        console.log("usage: sgpk_writer.mjs <in.sgpk> <out.sgpk>");
        process.exit(2);
    }
    const reader = new Reader(process.argv[2]);
    const structures = reader.structures.map((info, index) => ({
        name: info.name,
        min: info.min,
        size: info.size,
        palette: reader.palettes[index].map((item) => ({ name: item.name, states: item.states })),
        grid: Array.from(reader.decodeGrid(index)),
        liquids: [],
        blockEntities: [],
        edition: info.edition ?? 0,
        editionVersion: info.editionVersion ?? 0,
        sourcePack: info.sourcePack ?? "",
        containers: info.containers ?? [],
    }));
    const bytes = writeSgpk(process.argv[3], structures);
    console.log(`wrote ${process.argv[3]}: ${bytes} B, ${structures.length} structure(s)`);
}

if (process.argv[1] && /sgpk_writer\.mjs$/.test(process.argv[1].replace(/\\/g, "/"))) {
    main();
}
