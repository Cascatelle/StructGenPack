// Go 参考写入器：区块记录编码。
package main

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

