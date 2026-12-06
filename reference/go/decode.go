// SGPK Go 参考解析器：整条记录与最终网格解码。
package main

import (
    "encoding/binary"
    "fmt"
    "io"
)

func (r *Reader) decodeFlat(flat ChunkRef, volume int) ([]int32, error) {
    if int(flat.Pack) >= len(r.packs) {
        return nil, fmt.Errorf("flat pack out of range")
    }
    pack := r.packs[flat.Pack]
    pos := int(flat.Off)
    if pos >= len(pack) {
        return nil, io.ErrUnexpectedEOF
    }
    if pack[pos] == 4 {
        pos++
        target, err := readVarint(pack, &pos)
        if err != nil {
            return nil, err
        }
        pos = int(target)
    }
    if pack[pos] != 5 {
        return nil, fmt.Errorf("flat record expected")
    }
    width := int(pack[pos+1])
    pos += 2
    grid := make([]int32, volume)
    acc, bits := uint64(0), uint(0)
    mask := uint64(1)<<uint(width) - 1
    for i := 0; i < volume; i++ {
        for bits < uint(width) {
            acc |= uint64(pack[pos]) << bits
            pos++
            bits += 8
        }
        value := int32(acc & mask)
        if value == 0 {
            grid[i] = -1
        } else {
            grid[i] = value
        }
        acc >>= uint(width)
        bits -= uint(width)
    }
    return grid, nil
}

func (r *Reader) DecodeGrid(index int) ([]int32, error) {
    s := r.structs[index]
    sx, sy, sz := int(s.Size[0]), int(s.Size[1]), int(s.Size[2])
    volume := sx * sy * sz
    if s.Flags&1 != 0 {
        return r.decodeFlat(s.Flat, volume)
    }
    grid := make([]int32, volume)
    for i := range grid {
        grid[i] = -1
    }
    for _, ref := range s.Chunks {
        ids, dx, dy, dz, err := r.chunkIDs(ref.Pack, ref.Off)
        if err != nil {
            return nil, err
        }
        baseX := int(ref.CX)*chunkSize - int(s.Min[0])
        baseY := int(ref.CY)*chunkSize - int(s.Min[1])
        baseZ := int(ref.CZ)*chunkSize - int(s.Min[2])
        xs, ys, zs := maxInt(0, -baseX), maxInt(0, -baseY), maxInt(0, -baseZ)
        cell := 0
        for y := ys; y < ys+int(dy); y++ {
            for z := zs; z < zs+int(dz); z++ {
                for x := xs; x < xs+int(dx); x++ {
                    value := ids[cell]
                    cell++
                    if value == 0 {
                        continue
                    }
                    wx, wy, wz := baseX+x, baseY+y, baseZ+z
                    if wx < 0 || wx >= sx || wy < 0 || wy >= sy || wz < 0 || wz >= sz {
                        return nil, fmt.Errorf("chunk out of bounds")
                    }
                    grid[wx*sy*sz+wy*sz+wz] = value
                }
            }
        }
    }
    return grid, nil
}

func maxInt(a, b int) int {
    if a > b {
        return a
    }
    return b
}

