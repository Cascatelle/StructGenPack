// SGPK 纯 JS 参考解析器（Node，无第三方依赖）。
//   node tools/sgpk-lib/reference/js/sgpk.mjs tools/sgpk-lib/conformance
import { parseEditions, parseItems } from "./sgpk_sections.mjs";
import fs from "node:fs";
import path from "node:path";
import zlib from "node:zlib";

const HEADER_SIZE = 64;
const SECTION_SIZE = 40;
const CHUNK = 16;
const CELLS = CHUNK * CHUNK * CHUNK;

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

class Cursor {
  constructor(buf, pos = 0) {
    this.buf = buf;
    this.pos = pos;
  }
  u8() { return this.buf[this.pos++]; }
  u16() { const v = this.buf.readUInt16LE(this.pos); this.pos += 2; return v; }
  u32() { const v = this.buf.readUInt32LE(this.pos); this.pos += 4; return v; }
  u64() { const v = this.buf.readBigUInt64LE(this.pos); this.pos += 8; return Number(v); }
  varint() {
    let value = 0, shift = 0;
    for (;;) {
      const byte = this.u8();
      value += (byte & 0x7f) * 2 ** shift;
      if (!(byte & 0x80)) return value;
      shift += 7;
    }
  }
  str() {
    const len = this.u16();
    const out = this.buf.toString("utf8", this.pos, this.pos + len);
    this.pos += len;
    return out;
  }
}

function floor16(v) { return Math.floor(v / 16); }

class Reader {
  constructor(file) {
    this.data = fs.readFileSync(file);
    const c = new Cursor(this.data);
    const magic = this.data.toString("latin1", 0, 4);
    if (magic !== "SGPK") throw new Error("not an SGPK file");
    c.pos = 4;
    const major = c.u16();
    c.u16();
    const headerSize = c.u32();
    c.u32();
    const fileSize = c.u64();
    const sectionCount = c.u32();
    c.u32();
    c.u64();
    c.u64();
    const headerCrc = c.u32();
    if (major !== 1 || headerSize !== HEADER_SIZE || fileSize !== this.data.length) {
      throw new Error("truncated SGPK file");
    }
    const head = Buffer.from(this.data.subarray(0, 60));
    head.writeUInt32LE(0, 48);
    if (crc32(head) !== headerCrc) throw new Error("header checksum mismatch");

    this.packs = [];
    let manifest = null;
    let palette = null;
    let editionRaw = null;
    let itemsRaw = null;
    for (let i = 0; i < sectionCount; i++) {
      const s = new Cursor(this.data, HEADER_SIZE + i * SECTION_SIZE);
      const type = s.u32();
      s.u32();
      const offset = s.u64();
      const stored = s.u64();
      const raw = s.u64();
      const checksum = s.u32();
      const blob = this.data.subarray(offset, offset + stored);
      if (blob.length !== stored || crc32(blob) !== checksum) throw new Error(`section ${i} checksum mismatch`);
      const decoded = zlib.inflateRawSync(blob);
      if (decoded.length !== raw) throw new Error(`section ${i} size mismatch`);
      if (type === 1) manifest = decoded;
      else if (type === 2) palette = decoded;
      else if (type === 4) this.packs.push(decoded);
      else if (type === 8) editionRaw = decoded;
      else if (type === 9) itemsRaw = decoded;
    }
    if (!manifest || !palette) throw new Error("missing manifest/palette");
    this.palettes = this.parsePalette(palette);
    this.structures = this.parseManifest(manifest);
    if (editionRaw) parseEditions(this.structures, editionRaw);
    if (itemsRaw) parseItems(this.structures, itemsRaw);
  }

  parsePalette(buf) {
    const c = new Cursor(buf);
    const out = [];
    let previous = Buffer.alloc(0);
    while (c.pos < buf.length) {
      const count = c.u32();
      const items = [];
      for (let i = 0; i < count; i++) {
        const common = c.varint();
        const suffix = c.varint();
        const entry = Buffer.concat([previous.subarray(0, common), buf.subarray(c.pos, c.pos + suffix)]);
        c.pos += suffix;
        const e = new Cursor(entry);
        const name = e.str();
        const stateCount = e.u16();
        const states = [];
        for (let s = 0; s < stateCount; s++) {
          states.push({ key: e.str(), type: e.u8(), value: e.str() });
        }
        if (e.pos !== entry.length) throw new Error("palette trailing bytes");
        items.push({ name, states });
        previous = entry;
      }
      out.push(items);
    }
    return out;
  }

  parseManifest(buf) {
    const c = new Cursor(buf);
    const major = c.u16();
    c.u16();
    const count = c.u16();
    if (major !== 1) throw new Error("manifest version mismatch");
    const out = [];
    for (let n = 0; n < count; n++) {
      const name = c.str();
      const min = [c.u32() | 0, c.u32() | 0, c.u32() | 0];
      const size = [c.u32() | 0, c.u32() | 0, c.u32() | 0];
      const cells = c.u64();
      const flags = c.u8();
      const chunkCount = c.u32();
      if (flags & 1) {
        const packDelta = c.varint();
        const offset = c.varint();
        out.push({ name, min, size, cells, flags, flat: [packDelta, offset], chunks: [] });
        continue;
      }
      const cx0 = floor16(min[0]), cy0 = floor16(min[1]), cz0 = floor16(min[2]);
      const cx1 = floor16(min[0] + size[0] - 1);
      const cy1 = floor16(min[1] + size[1] - 1);
      const cz1 = floor16(min[2] + size[2] - 1);
      const gx = cx1 - cx0 + 1, gy = cy1 - cy0 + 1, gz = cz1 - cz0 + 1;
      const bits = gx * gy * gz;
      const bitmap = buf.subarray(c.pos, c.pos + Math.ceil(bits / 8));
      c.pos += Math.ceil(bits / 8);
      const chunks = [];
      let previousPack = 0, previousOff = 0;
      for (let bit = 0; bit < bits; bit++) {
        if (!((bitmap[bit >> 3] >> (bit & 7)) & 1)) continue;
        const packDelta = c.varint();
        const offset = c.varint();
        const packId = previousPack + packDelta;
        const resolved = packDelta === 0 ? previousOff + offset : offset;
        const rest = Math.floor(bit / gx);
        const cx = cx0 + (bit % gx);
        const cz = cz0 + (rest % gz);
        const cy = cy0 + Math.floor(rest / gz);
        chunks.push([cx, cy, cz, packId, resolved]);
        previousPack = packId;
        previousOff = resolved;
      }
      if (chunks.length !== chunkCount) throw new Error("chunk count mismatch");
      out.push({ name, min, size, cells, flags, flat: null, chunks });
    }
    return out;
  }

  chunkIds(packId, offset) {
    const pack = this.packs[packId];
    if (pack[offset] === 4) {
      const c = new Cursor(pack, offset + 1);
      offset = c.varint();
    }
    const c = new Cursor(pack, offset);
    const mode = c.u8();
    const dx = c.u8(), dy = c.u8(), dz = c.u8();
    const cells = dx * dy * dz;
    const out = new Int32Array(cells);
    if (mode === 0) {
      return { ids: out.fill(c.u32()), dx, dy, dz };
    }
    if (mode === 6) {
      const count = c.u16();
      for (let i = 0; i < count; i++) {
        const index = c.varint();
        const value = c.varint();
        out[index] = value;
      }
      return { ids: out, dx, dy, dz };
    }
    if (mode === 7) {
      const width = c.u8();
      let acc = 0, bits = 0;
      for (let i = 0; i < cells; i++) {
        while (bits < width) { acc |= pack[c.pos++] << bits; bits += 8; }
        out[i] = acc & ((1 << width) - 1);
        acc >>>= width;
        bits -= width;
      }
      return { ids: out, dx, dy, dz };
    }
    const count = c.u16();
    const table = [];
    for (let i = 0; i < count; i++) table.push(c.varint());
    if (mode === 1) {
      const width = c.u8();
      let acc = 0, bits = 0;
      const mask = (1 << width) - 1;
      for (let i = 0; i < cells; i++) {
        while (bits < width) { acc |= pack[c.pos++] << bits; bits += 8; }
        out[i] = table[acc & mask];
        acc >>>= width;
        bits -= width;
      }
      return { ids: out, dx, dy, dz };
    }
    if (mode === 2) {
      let index = 0;
      while (index < cells) {
        const run = c.varint();
        const local = c.varint();
        out.fill(table[local], index, index + run);
        index += run;
      }
      return { ids: out, dx, dy, dz };
    }
    if (mode === 3) {
      for (let z = 0; z < dz; z++) {
        for (let x = 0; x < dx; x++) {
          let y = 0;
          while (y < dy) {
            const run = c.varint();
            const local = c.varint();
            for (let k = 0; k < run; k++) out[((y + k) * dz + z) * dx + x] = table[local];
            y += run;
          }
        }
      }
      return { ids: out, dx, dy, dz };
    }
    throw new Error(`unknown chunk mode ${mode}`);
  }

  decodeFlat(entry, volume) {
    const [packId, offset] = entry.flat;
    let pack = this.packs[packId];
    let pos = offset;
    if (pack[pos] === 4) {
      const c = new Cursor(pack, pos + 1);
      pos = c.varint();
    }
    if (pack[pos] !== 5) throw new Error("flat record expected");
    const width = pack[pos + 1];
    pos += 2;
    const grid = new Int32Array(volume).fill(-1);
    let acc = 0, bits = 0;
    for (let i = 0; i < volume; i++) {
      while (bits < width) { acc |= pack[pos++] << bits; bits += 8; }
      const value = acc & ((1 << width) - 1);
      grid[i] = value === 0 ? -1 : value;
      acc >>>= width;
      bits -= width;
    }
    return grid;
  }

  decodeGrid(index) {
    const s = this.structures[index];
    const [sx, sy, sz] = s.size;
    const volume = sx * sy * sz;
    if (s.flags & 1) return this.decodeFlat(s, volume);
    const grid = new Int32Array(volume).fill(-1);
    for (const [cx, cy, cz, packId, offset] of s.chunks) {
      const { ids, dx, dy, dz } = this.chunkIds(packId, offset);
      const baseX = cx * CHUNK - s.min[0];
      const baseY = cy * CHUNK - s.min[1];
      const baseZ = cz * CHUNK - s.min[2];
      const xs = Math.max(0, -baseX), ys = Math.max(0, -baseY), zs = Math.max(0, -baseZ);
      let cell = 0;
      for (let y = ys; y < ys + dy; y++) {
        for (let z = zs; z < zs + dz; z++) {
          for (let x = xs; x < xs + dx; x++) {
            const value = ids[cell++];
            if (value === 0) continue;
            const wx = baseX + x, wy = baseY + y, wz = baseZ + z;
            if (wx < 0 || wx >= sx || wy < 0 || wy >= sy || wz < 0 || wz >= sz) throw new Error("chunk out of bounds");
            grid[wx * sy * sz + wy * sz + wz] = value;
          }
        }
      }
    }
    return grid;
  }
}

function fnvGrid(grid) {
  let hash = 1469598103934665603n;
  const prime = 1099511628211n;
  const mask = 0xffffffffffffffffn;
  const buf = Buffer.alloc(4);
  for (const cell of grid) {
    buf.writeInt32LE(cell, 0);
    for (const byte of buf) {
      hash ^= BigInt(byte);
      hash = (hash * prime) & mask;
    }
  }
  return "0x" + hash.toString(16).padStart(16, "0");
}

function main() {
  const raw = process.argv[2] ?? "examples/sample.sgpk";
  let target = raw;
  let expectedPath = null;
  try {
    if (fs.statSync(raw).isDirectory()) {
      target = path.join(raw, "sample.sgpk");
      expectedPath = path.join(raw, "expected.json");
    }
  } catch (e) {
    console.log(`[FAIL] ${e.message}`);
    process.exit(1);
  }
  const reader = new Reader(target);
  let failures = 0;
  let expected = null;
  if (expectedPath && fs.existsSync(expectedPath)) {
    expected = JSON.parse(fs.readFileSync(expectedPath, "utf8"));
  }
  reader.structures.forEach((actual, index) => {
    const want = expected ? expected.structures[index] : null;
    if (want) {
      if (!want) { console.log(`[FAIL] missing expected ${index}`); failures++; return; }
      for (const key of ["name", "cells"]) if (actual[key] !== want[key]) { console.log(`[FAIL] ${key}`); failures++; }
      for (const key of ["min", "size"]) if (JSON.stringify(actual[key]) !== JSON.stringify(want[key])) { console.log(`[FAIL] ${key}`); failures++; }
      const palette = reader.palettes[index];
      if (palette.length !== want.palette.length) { console.log("[FAIL] palette count"); failures++; }
      palette.forEach((item, p) => {
        const w = want.palette[p];
        if (!w || item.name !== w.name) { console.log("[FAIL] palette name"); failures++; return; }
        const norm = item.states.map((s) => `${s.key}=${s.value}:${s.type}`).join(",");
        const wantNorm = w.states.map((s) => `${s.key}=${s.value}:${s.type}`).join(",");
        if (norm !== wantNorm) { console.log("[FAIL] palette states"); failures++; }
      });
      const hash = fnvGrid(reader.decodeGrid(index));
      if (hash !== want.grid_fnv1a64) { console.log(`[FAIL] grid hash ${hash} != ${want.grid_fnv1a64}`); failures++; }
      else console.log(`[ok] ${actual.name}: grid hash matches`);
    } else {
      const hash = fnvGrid(reader.decodeGrid(index));
      console.log(`[ok] ${actual.name}: ${actual.size.join("x")}, palette=${reader.palettes[index].length}, fnv=${hash}`);
    }
  });
  console.log(failures === 0 ? "[ok] JS reference reader passed" : `[FAIL] ${failures} checks failed`);
  process.exit(failures === 0 ? 0 : 1);
}

if (process.argv[1] && /sgpk\.mjs$/.test(process.argv[1].replace(/\\/g, "/"))) {
  main();
}
export { Reader, fnvGrid, crc32 };
