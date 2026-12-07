// SGPK 纯 Go 写入器（标准库，无 cgo），与 reader.go 配套。
// 参考 Python/JS 的同一写法：分块位打包 + 单文件多包 + raw deflate。
//
// 当前机器没有 Go 工具链，本文件为源码就绪状态；有 Go 的环境下可直接：
//   go build -o sgpk.exe .
//   ./sgpk.exe write conformance/sample.sgpk out.sgpk
package main

import (
    "bytes"
    "compress/flate"
    "encoding/binary"
    "fmt"
    "hash/crc32"
    "os"
)

const (
    headerSize  = 64
    sectionSize = 40
    chunkSize   = 16
    airName     = "minecraft:air"
)

// WriterState 调色板状态（Type 沿用 NBT：1=Byte 3=Int 8=String）。
type WriterState struct {
    Key   string
    Value string
    Type  uint8
}

// WriterPaletteItem 调色板项；0 号必须是默认方块。
type WriterPaletteItem struct {
    Name   string
    States []WriterState
}

// WriterBlockEntity 方块实体（cell + 原始 NBT 字节）。
type WriterBlockEntity struct {
    Cell uint64
    Nbt  []byte
}

// WriterStructure 写入一个结构所需的数据。
type WriterStructure struct {
    Name          string
    Min           [3]int32
    Size          [3]int32
    Palette       []WriterPaletteItem
    Grid          []int32
    Liquids       [][2]uint32
    BlockEntities []WriterBlockEntity
}

func isAirName(name string) bool {
    return name == airName || name == "minecraft:cave_air" || name == "minecraft:void_air" ||
        name == "minecraft:structure_void"
}

func appendU16(out []byte, v uint16) []byte {
    var b [2]byte
    binary.LittleEndian.PutUint16(b[:], v)
    return append(out, b[:]...)
}
func appendU32(out []byte, v uint32) []byte {
    var b [4]byte
    binary.LittleEndian.PutUint32(b[:], v)
    return append(out, b[:]...)
}
func appendU64(out []byte, v uint64) []byte {
    var b [8]byte
    binary.LittleEndian.PutUint64(b[:], v)
    return append(out, b[:]...)
}
func appendVarint(out []byte, v uint32) []byte {
    for v >= 0x80 {
        out = append(out, byte(v)|0x80)
        v >>= 7
    }
    return append(out, byte(v))
}
func appendShortString(out []byte, s string) []byte {
    raw := []byte(s)
    out = appendU16(out, uint16(len(raw)))
    return append(out, raw...)
}
func deflateRaw(raw []byte) []byte {
    var buf bytes.Buffer
    writer, _ := flate.NewWriter(&buf, flate.BestCompression)
    _, _ = writer.Write(raw)
    _ = writer.Close()
    return buf.Bytes()
}
func floor16(v int32) int32 {
    if v >= 0 {
        return v / chunkSize
    }
    return -((-v + chunkSize - 1) / chunkSize)
}

type normalizedStructure struct {
    name     string
    min      [3]int32
    size     [3]int32
    palette  []WriterPaletteItem
    grid     []int32
    liquids  [][2]uint32
    entities []WriterBlockEntity
}

func normalize(structure WriterStructure) (normalizedStructure, error) {
    if len(structure.Palette) == 0 {
        return normalizedStructure{}, fmt.Errorf("palette is empty")
    }
    size := structure.Size
    volume := int(size[0]) * int(size[1]) * int(size[2])
    grid := structure.Grid
    if len(grid) == 0 {
        grid = make([]int32, volume)
        for i := range grid {
            grid[i] = -1
        }
    }
    if len(grid) != volume {
        return normalizedStructure{}, fmt.Errorf("grid length %d != volume %d", len(grid), volume)
    }
    airIndex := -1
    for i, item := range structure.Palette {
        if isAirName(item.Name) {
            airIndex = i
            break
        }
    }
    if airIndex < 0 {
        airIndex = 0
    }
    remap := make([]int32, len(structure.Palette))
    ordered := []WriterPaletteItem{structure.Palette[airIndex]}
    for i, item := range structure.Palette {
        if i == airIndex {
            continue
        }
        remap[i] = int32(len(ordered))
        ordered = append(ordered, item)
    }
    out := make([]int32, volume)
    for i, value := range grid {
        if value < 0 || int(value) >= len(structure.Palette) || int(value) == airIndex {
            out[i] = -1
        } else {
            out[i] = remap[value]
        }
    }
    return normalizedStructure{
        name: structure.Name, min: structure.Min, size: size,
        palette: ordered, grid: out,
        liquids: structure.Liquids, entities: structure.BlockEntities,
    }, nil
}

func encodeChunk(ids []int32, dims [3]uint8) []byte {
    unique := map[int32]uint16{}
    local := make([]uint16, len(ids))
    for i, value := range ids {
        if _, ok := unique[value]; !ok {
            unique[value] = uint16(len(unique))
        }
        local[i] = unique[value]
    }
    uniform := len(unique) == 1
    out := []byte{0}
    if !uniform {
        out[0] = 1
    }
    out = append(out, dims[0], dims[1], dims[2])
    if uniform {
        for value := range unique {
            out = appendU32(out, uint32(value))
        }
        return out
    }
    table := make([]int32, len(unique))
    for value, index := range unique {
        table[index] = value
    }
    out = appendU16(out, uint16(len(table)))
    for _, value := range table {
        out = appendVarint(out, uint32(value))
    }
    width := uint8(1)
    for (1 << width) < len(table) {
        width++
    }
    out = append(out, width)
    acc, bits := uint32(0), uint(0)
    for _, value := range local {
        acc |= uint32(value) << bits
        bits += uint(width)
        for bits >= 8 {
            out = append(out, byte(acc))
            acc >>= 8
            bits -= 8
        }
    }
    if bits > 0 {
        out = append(out, byte(acc))
    }
    return out
}

// WriteSgpk 写一个 .sgpk 文件，返回文件字节数。
func WriteSgpk(path string, structures []WriterStructure) (int, error) {
    normalized := make([]normalizedStructure, 0, len(structures))
    for _, structure := range structures {
        item, err := normalize(structure)
        if err != nil {
            return 0, err
        }
        normalized = append(normalized, item)
    }

    packs := [][]byte{{}}
    packSizes := []int{0}
    type manifestEntry struct {
        bitmap []byte
        refs   [][2]uint32 // pack index, offset
        cells  uint64
    }
    entries := make([]manifestEntry, 0, len(normalized))

    for _, structure := range normalized {
        sx, sy, sz := structure.size[0], structure.size[1], structure.size[2]
        minx, miny, minz := structure.min[0], structure.min[1], structure.min[2]
        cx0, cy0, cz0 := floor16(minx), floor16(miny), floor16(minz)
        cx1, cy1, cz1 := floor16(minx+sx-1), floor16(miny+sy-1), floor16(minz+sz-1)
        gx, gy, gz := cx1-cx0+1, cy1-cy0+1, cz1-cz0+1
        bits := int(gx * gy * gz)
        bitmap := make([]byte, (bits+7)/8)
        refs := make([][2]uint32, 0, bits)
        var cells uint64
        for cy := cy0; cy <= cy1; cy++ {
            for cz := cz0; cz <= cz1; cz++ {
                for cx := cx0; cx <= cx1; cx++ {
                    bx := cx*chunkSize - minx
                    by := cy*chunkSize - miny
                    bz := cz*chunkSize - minz
                    xs, xe := maxInt32(0, -bx), minInt32(chunkSize, sx-bx)
                    ys, ye := maxInt32(0, -by), minInt32(chunkSize, sy-by)
                    zs, ze := maxInt32(0, -bz), minInt32(chunkSize, sz-bz)
                    if xs >= xe || ys >= ye || zs >= ze {
                        continue
                    }
                    dx, dy, dz := xe-xs, ye-ys, ze-zs
                    ids := make([]int32, 0, dx*dy*dz)
                    for y := ys; y < ye; y++ {
                        for z := zs; z < ze; z++ {
                            for x := xs; x < xe; x++ {
                                value := structure.grid[(bx+x)*sy*sz+(by+y)*sz+(bz+z)]
                                if value >= 0 {
                                    cells++
                                }
                                if value < 0 {
                                    value = 0
                                }
                                ids = append(ids, value)
                            }
                        }
                    }
                    body := encodeChunk(ids, [3]uint8{uint8(dx), uint8(dy), uint8(dz)})
                    packIndex := len(packs) - 1
                    if packSizes[packIndex]+len(body) > 1<<20 && packSizes[packIndex] > 0 {
                        packs = append(packs, nil)
                        packSizes = append(packSizes, 0)
                        packIndex = len(packs) - 1
                    }
                    bit := int((cy-cy0)*gz*gx + (cz-cz0)*gx + (cx-cx0))
                    bitmap[bit>>3] |= 1 << (bit & 7)
                    refs = append(refs, [2]uint32{uint32(packIndex), uint32(packSizes[packIndex])})
                    packs[packIndex] = append(packs[packIndex], body...)
                    packSizes[packIndex] += len(body)
                }
            }
        }
        entries = append(entries, manifestEntry{bitmap: bitmap, refs: refs, cells: cells})
    }

    var manifest []byte
    manifest = appendU16(manifest, 1)
    manifest = appendU16(manifest, 1)
    manifest = appendU16(manifest, uint16(len(normalized)))
    for i, structure := range normalized {
        entry := entries[i]
        manifest = appendShortString(manifest, structure.name)
        for _, value := range structure.min {
            var b [4]byte
            binary.LittleEndian.PutUint32(b[:], uint32(value))
            manifest = append(manifest, b[:]...)
        }
        for _, value := range structure.size {
            var b [4]byte
            binary.LittleEndian.PutUint32(b[:], uint32(value))
            manifest = append(manifest, b[:]...)
        }
        manifest = appendU64(manifest, entry.cells)
        manifest = append(manifest, 0) // flags: chunked
        manifest = appendU32(manifest, uint32(len(entry.refs)))
        manifest = append(manifest, entry.bitmap...)
        var prevPack, prevOffset uint32
        for _, ref := range entry.refs {
            if ref[0] == prevPack {
                manifest = appendVarint(manifest, 0)
                manifest = appendVarint(manifest, ref[1]-prevOffset)
            } else {
                manifest = appendVarint(manifest, ref[0]-prevPack)
                manifest = appendVarint(manifest, ref[1])
            }
            prevPack, prevOffset = ref[0], ref[1]
        }
    }

    var paletteRaw []byte
    for _, structure := range normalized {
        paletteRaw = appendU32(paletteRaw, uint32(len(structure.palette)))
        previous := []byte{}
        for _, item := range structure.palette {
            var entry []byte
            entry = appendShortString(entry, item.Name)
            entry = appendU16(entry, uint16(len(item.States)))
            for _, state := range item.States {
                entry = appendShortString(entry, state.Key)
                entry = append(entry, state.Type)
                entry = appendShortString(entry, state.Value)
            }
            common := 0
            for common < len(previous) && common < len(entry) && previous[common] == entry[common] {
                common++
            }
            paletteRaw = appendVarint(paletteRaw, uint32(common))
            paletteRaw = appendVarint(paletteRaw, uint32(len(entry)-common))
            paletteRaw = append(paletteRaw, entry[common:]...)
            previous = entry
        }
    }

    var liquidRaw, entityRaw []byte
    anyLiquid, anyEntity := false, false
    for _, structure := range normalized {
        liquidRaw = appendU32(liquidRaw, uint32(len(structure.liquids)))
        for _, liquid := range structure.liquids {
            liquidRaw = appendVarint(liquidRaw, liquid[0])
            liquidRaw = appendVarint(liquidRaw, liquid[1])
            anyLiquid = true
        }
        entityRaw = appendU32(entityRaw, uint32(len(structure.entities)))
        for _, entity := range structure.entities {
            entityRaw = appendVarint(entityRaw, uint32(entity.Cell))
            entityRaw = appendVarint(entityRaw, uint32(len(entity.Nbt)))
            entityRaw = append(entityRaw, entity.Nbt...)
            anyEntity = true
        }
    }

    type section struct {
        typ    uint32
        raw    []byte
        stored []byte
        crc    uint32
        offset uint64
    }
    sections := []*section{{typ: 1, raw: manifest}, {typ: 2, raw: paletteRaw}}
    if anyLiquid {
        sections = append(sections, &section{typ: 6, raw: liquidRaw})
    }
    if anyEntity {
        sections = append(sections, &section{typ: 7, raw: entityRaw})
    }
    for _, pack := range packs {
        sections = append(sections, &section{typ: 4, raw: pack})
    }
    for _, item := range sections {
        item.stored = deflateRaw(item.raw)
        item.crc = crc32.ChecksumIEEE(item.stored)
    }
    offset := uint64(headerSize + len(sections)*sectionSize)
    for _, item := range sections {
        item.offset = offset
        offset += uint64(len(item.stored))
    }
    totalSize := offset

    header := make([]byte, headerSize)
    copy(header[0:4], []byte("SGPK"))
    binary.LittleEndian.PutUint16(header[4:], 1)
    binary.LittleEndian.PutUint16(header[6:], 1)
    binary.LittleEndian.PutUint32(header[8:], headerSize)
    binary.LittleEndian.PutUint64(header[16:], totalSize)
    binary.LittleEndian.PutUint32(header[24:], uint32(len(sections)))
    binary.LittleEndian.PutUint64(header[32:], uint64(headerSize+len(sections)*sectionSize))
    binary.LittleEndian.PutUint64(header[40:], uint64(len(manifest)))
    crcBuffer := append([]byte{}, header[:60]...)
    binary.LittleEndian.PutUint32(crcBuffer[48:], 0)
    binary.LittleEndian.PutUint32(header[48:], crc32.ChecksumIEEE(crcBuffer))

    file := append([]byte{}, header...)
    for _, item := range sections {
        entry := make([]byte, sectionSize)
        binary.LittleEndian.PutUint32(entry[0:], item.typ)
        binary.LittleEndian.PutUint64(entry[8:], item.offset)
        binary.LittleEndian.PutUint64(entry[16:], uint64(len(item.stored)))
        binary.LittleEndian.PutUint64(entry[24:], uint64(len(item.raw)))
        binary.LittleEndian.PutUint32(entry[32:], item.crc)
        file = append(file, entry...)
    }
    for _, item := range sections {
        file = append(file, item.stored...)
    }
    if err := os.WriteFile(path, file, 0o644); err != nil {
        return 0, err
    }
    return len(file), nil
}

func maxInt32(a, b int32) int32 {
    if a > b {
        return a
    }
    return b
}

func minInt32(a, b int32) int32 {
    if a < b {
        return a
    }
    return b
}
