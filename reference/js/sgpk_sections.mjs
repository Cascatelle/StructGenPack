// SGPK 1.2 可选段解析：版本方言（type 8）与容器物品（type 9）。
// 独立模块，供 sgpk.mjs 使用；保持最小游标实现，避免循环依赖。

class Cursor {
  constructor(buf) { this.buf = buf; this.pos = 0; }
  u8() { return this.buf[this.pos++]; }
  u16() { const v = this.buf.readUInt16LE(this.pos); this.pos += 2; return v; }
  u32() { const v = this.buf.readUInt32LE(this.pos); this.pos += 4; return v; }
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

function parseEditions(structures, buf) {
const c = new Cursor(buf);
for (const entry of structures) {
  entry.edition = c.u8();
  const flags = c.u8();
  if (flags & 1) entry.editionVersion = c.u32();
  if (flags & 2) entry.sourcePack = c.str();
}
if (c.pos !== buf.length) throw new Error("edition section trailing bytes");
}

function parseItems(structures, buf) {
const c = new Cursor(buf);
for (const entry of structures) {
  const count = c.u32();
  const volume = entry.size[0] * entry.size[1] * entry.size[2];
  entry.containers = [];
  for (let i = 0; i < count; i++) {
    const cell = c.varint();
    const itemCount = c.u32();
    if (cell >= volume) throw new Error("container cell out of range");
    const items = [];
    for (let k = 0; k < itemCount; k++) {
      const slot = c.varint();
      const id = c.str();
      const itemCountValue = c.u16();
      const damage = c.u16();
      const dataLen = c.varint();
      const data = buf.subarray(c.pos, c.pos + dataLen);
      c.pos += dataLen;
      items.push({ slot, id, count: itemCountValue, damage, data: Buffer.from(data) });
    }
    entry.containers.push({ cell, items });
  }
}
if (c.pos !== buf.length) throw new Error("items section trailing bytes");
}


export { parseEditions, parseItems };
