// SGPK 的 Go 参考解析器：打开、manifest/调色板、区块解码（格式 1.2）。
package main

import (
    "bytes"
    "compress/flate"
    "encoding/binary"
    "fmt"
    "hash/crc32"
    "hash/fnv"
    "io"
    "os"
)

func Open(path string) (*Reader, error) {
    data, err := os.ReadFile(path)
    if err != nil {
        return nil, err
    }
    if len(data) < headerSize || string(data[:4]) != "SGPK" {
        return nil, fmt.Errorf("not an SGPK file")
    }
    if binary.LittleEndian.Uint16(data[4:]) != 1 {
        return nil, fmt.Errorf("unsupported SGPK major version")
    }
    headerSizeRead := binary.LittleEndian.Uint32(data[8:])
    fileSize := binary.LittleEndian.Uint64(data[16:])
    sectionCount := binary.LittleEndian.Uint32(data[24:])
    headerCRC := binary.LittleEndian.Uint32(data[48:])
    if headerSizeRead != headerSize || fileSize != uint64(len(data)) {
        return nil, fmt.Errorf("truncated SGPK file")
    }
    head := append([]byte(nil), data[:60]...)
    for i := 48; i < 52; i++ {
        head[i] = 0
    }
    if crc32.ChecksumIEEE(head) != headerCRC {
        return nil, fmt.Errorf("header checksum mismatch")
    }

    r := &Reader{data: data}
    var manifest, palette, editionRaw, itemsRaw []byte
    for i := uint32(0); i < sectionCount; i++ {
        base := headerSize + int(i)*sectionSize
        if base+sectionSize > len(data) {
            return nil, io.ErrUnexpectedEOF
        }
        sectionType := binary.LittleEndian.Uint32(data[base:])
        offset := binary.LittleEndian.Uint64(data[base+8:])
        stored := binary.LittleEndian.Uint64(data[base+16:])
        raw := binary.LittleEndian.Uint64(data[base+24:])
        checksum := binary.LittleEndian.Uint32(data[base+32:])
        if offset+stored > uint64(len(data)) {
            return nil, fmt.Errorf("section out of bounds")
        }
        blob := data[offset : offset+stored]
        if crc32.ChecksumIEEE(blob) != checksum {
            return nil, fmt.Errorf("section %d checksum mismatch", i)
        }
        inflater := flate.NewReader(bytes.NewReader(blob))
        decoded, err := io.ReadAll(inflater)
        inflater.Close()
        if err != nil || uint64(len(decoded)) != raw {
            return nil, fmt.Errorf("section %d decompress failed", i)
        }
        switch sectionType {
        case 1:
            manifest = decoded
        case 2:
            palette = decoded
        case 4:
            r.packs = append(r.packs, decoded)
        case 8:
            editionRaw = decoded
        case 9:
            itemsRaw = decoded
        }
    }
    if manifest == nil || palette == nil {
        return nil, fmt.Errorf("missing manifest/palette")
    }
    if err := r.parsePalette(palette); err != nil {
        return nil, err
    }
    if err := r.parseManifest(manifest); err != nil {
        return nil, err
    }
    if len(r.palettes) != len(r.structs) {
        return nil, fmt.Errorf("palette/structure count mismatch")
    }
    if editionRaw != nil {
        if err := r.parseEditions(editionRaw); err != nil {
            return nil, err
        }
    }
    if itemsRaw != nil {
        if err := r.parseItems(itemsRaw); err != nil {
            return nil, err
        }
    }
    return r, nil
}

func (r *Reader) parsePalette(buf []byte) error {
    pos := 0
    previous := []byte{}
    for pos < len(buf) {
        count := binary.LittleEndian.Uint32(buf[pos:])
        pos += 4
        items := make([]PaletteItem, 0, count)
        for i := uint32(0); i < count; i++ {
            common, err := readVarint(buf, &pos)
            if err != nil {
                return err
            }
            suffix, err := readVarint(buf, &pos)
            if err != nil {
                return err
            }
            if int(common) > len(previous) || pos+int(suffix) > len(buf) {
                return io.ErrUnexpectedEOF
            }
            entry := append(append([]byte(nil), previous[:common]...), buf[pos:pos+int(suffix)]...)
            pos += int(suffix)
            cursor := 0
            name, err := readShortString(entry, &cursor)
            if err != nil {
                return err
            }
            stateCount, err := readU16(entry, &cursor)
            if err != nil {
                return err
            }
            states := make([]State, 0, stateCount)
            for s := uint16(0); s < stateCount; s++ {
                key, err := readShortString(entry, &cursor)
                if err != nil {
                    return err
                }
                if cursor >= len(entry) {
                    return io.ErrUnexpectedEOF
                }
                stateType := entry[cursor]
                cursor++
                value, err := readShortString(entry, &cursor)
                if err != nil {
                    return err
                }
                states = append(states, State{Key: key, Value: value, Type: stateType})
            }
            items = append(items, PaletteItem{Name: name, States: states})
            previous = entry
        }
        r.palettes = append(r.palettes, items)
    }
    return nil
}

func (r *Reader) parseManifest(buf []byte) error {
    pos := 0
    major, err := readU16(buf, &pos)
    if err != nil {
        return err
    }
    if major != 1 {
        return fmt.Errorf("manifest version mismatch")
    }
    pos += 2
    count, err := readU16(buf, &pos)
    if err != nil {
        return err
    }
    for n := uint16(0); n < count; n++ {
        var s Structure
        s.Name, err = readShortString(buf, &pos)
        if err != nil {
            return err
        }
        for axis := 0; axis < 3; axis++ {
            s.Min[axis] = int32(binary.LittleEndian.Uint32(buf[pos:]))
            pos += 4
        }
        for axis := 0; axis < 3; axis++ {
            s.Size[axis] = int32(binary.LittleEndian.Uint32(buf[pos:]))
            pos += 4
        }
        s.Cells = binary.LittleEndian.Uint64(buf[pos:])
        pos += 8
        s.Flags = buf[pos]
        pos++
        chunkCount := binary.LittleEndian.Uint32(buf[pos:])
        pos += 4
        if s.Flags&1 != 0 {
            packDelta, err := readVarint(buf, &pos)
            if err != nil {
                return err
            }
            offset, err := readVarint(buf, &pos)
            if err != nil {
                return err
            }
            s.Flat = ChunkRef{Pack: uint32(packDelta), Off: uint32(offset)}
            r.structs = append(r.structs, s)
            continue
        }
        cx0, cy0, cz0 := floor16(s.Min[0]), floor16(s.Min[1]), floor16(s.Min[2])
        cx1 := floor16(s.Min[0] + s.Size[0] - 1)
        cy1 := floor16(s.Min[1] + s.Size[1] - 1)
        cz1 := floor16(s.Min[2] + s.Size[2] - 1)
        gx, gy, gz := cx1-cx0+1, cy1-cy0+1, cz1-cz0+1
        bits := int(gx * gy * gz)
        bitmapLen := (bits + 7) / 8
        if pos+bitmapLen > len(buf) {
            return io.ErrUnexpectedEOF
        }
        bitmap := buf[pos : pos+bitmapLen]
        pos += bitmapLen
        previousPack, previousOff := uint32(0), uint32(0)
        for bit := 0; bit < bits; bit++ {
            if bitmap[bit>>3]>>(bit&7)&1 == 0 {
                continue
            }
            packDelta, err := readVarint(buf, &pos)
            if err != nil {
                return err
            }
            offset, err := readVarint(buf, &pos)
            if err != nil {
                return err
            }
            pack := previousPack + uint32(packDelta)
            resolved := uint32(offset)
            if packDelta == 0 {
                resolved = previousOff + uint32(offset)
            }
            rest := bit / int(gx)
            cx := cx0 + int32(bit%int(gx))
            cz := cz0 + int32(rest%int(gz))
            cy := cy0 + int32(rest/int(gz))
            s.Chunks = append(s.Chunks, ChunkRef{CX: cx, CY: cy, CZ: cz, Pack: pack, Off: resolved})
            previousPack, previousOff = pack, resolved
        }
        if uint32(len(s.Chunks)) != chunkCount {
            return fmt.Errorf("chunk count mismatch")
        }
        r.structs = append(r.structs, s)
    }
    return nil
}

func (r *Reader) chunkIDs(packID uint32, offset uint32) ([]int32, uint8, uint8, uint8, error) {
    if int(packID) >= len(r.packs) {
        return nil, 0, 0, 0, fmt.Errorf("pack out of range")
    }
    pack := r.packs[packID]
    if int(offset) >= len(pack) {
        return nil, 0, 0, 0, io.ErrUnexpectedEOF
    }
    pos := int(offset)
    if pack[pos] == 4 {
        pos++
        target, err := readVarint(pack, &pos)
        if err != nil {
            return nil, 0, 0, 0, err
        }
        pos = int(target)
    }
    mode := pack[pos]
    dx, dy, dz := pack[pos+1], pack[pos+2], pack[pos+3]
    pos += 4
    cells := int(dx) * int(dy) * int(dz)
    out := make([]int32, cells)
    if mode == 0 {
        value := int32(binary.LittleEndian.Uint32(pack[pos:]))
        for i := range out {
            out[i] = value
        }
        return out, dx, dy, dz, nil
    }
    if mode == 6 {
        count, err := readU16(pack, &pos)
        if err != nil {
            return nil, 0, 0, 0, err
        }
        for i := uint16(0); i < count; i++ {
            index, err := readVarint(pack, &pos)
            if err != nil {
                return nil, 0, 0, 0, err
            }
            value, err := readVarint(pack, &pos)
            if err != nil {
                return nil, 0, 0, 0, err
            }
            if int(index) >= len(out) {
                return nil, 0, 0, 0, fmt.Errorf("sparse index out of range")
            }
            out[index] = int32(value)
        }
        return out, dx, dy, dz, nil
    }
    if mode == 7 {
        width := int(pack[pos])
        pos++
        acc, bits := uint64(0), uint(0)
        mask := uint64(1)<<uint(width) - 1
        for i := 0; i < cells; i++ {
            for bits < uint(width) {
                acc |= uint64(pack[pos]) << bits
                pos++
                bits += 8
            }
            out[i] = int32(acc & mask)
            acc >>= uint(width)
            bits -= uint(width)
        }
        return out, dx, dy, dz, nil
    }
    count, err := readU16(pack, &pos)
    if err != nil {
        return nil, 0, 0, 0, err
    }
    table := make([]int32, count)
    for i := range table {
        v, err := readVarint(pack, &pos)
        if err != nil {
            return nil, 0, 0, 0, err
        }
        table[i] = int32(v)
    }
    switch mode {
    case 1:
        width := int(pack[pos])
        pos++
        acc, bits := uint64(0), uint(0)
        mask := uint64(1)<<uint(width) - 1
        for i := 0; i < cells; i++ {
            for bits < uint(width) {
                acc |= uint64(pack[pos]) << bits
                pos++
                bits += 8
            }
            out[i] = table[acc&mask]
            acc >>= uint(width)
            bits -= uint(width)
        }
    case 2:
        index := 0
        for index < cells {
            run, err := readVarint(pack, &pos)
            if err != nil {
                return nil, 0, 0, 0, err
            }
            local, err := readVarint(pack, &pos)
            if err != nil {
                return nil, 0, 0, 0, err
            }
            for k := uint64(0); k < run; k++ {
                out[index] = table[local]
                index++
            }
        }
    case 3:
        for z := 0; z < int(dz); z++ {
            for x := 0; x < int(dx); x++ {
                y := 0
                for y < int(dy) {
                    run, err := readVarint(pack, &pos)
                    if err != nil {
                        return nil, 0, 0, 0, err
                    }
                    local, err := readVarint(pack, &pos)
                    if err != nil {
                        return nil, 0, 0, 0, err
                    }
                    for k := uint64(0); k < run; k++ {
                        out[((y+int(k))*int(dz)+z)*int(dx)+x] = table[local]
                    }
                    y += int(run)
                }
            }
        }
    default:
        return nil, 0, 0, 0, fmt.Errorf("unknown chunk mode %d", mode)
    }
    return out, dx, dy, dz, nil
}

func fnvGrid(grid []int32) uint64 {
    h := fnv.New64a()
    var raw [4]byte
    for _, cell := range grid {
        binary.LittleEndian.PutUint32(raw[:], uint32(cell))
        h.Write(raw[:])
    }
    return h.Sum64()
}
