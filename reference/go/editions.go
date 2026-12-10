// Go 参考实现：1.2 的版本方言段（type 8）与容器物品段（type 9）。
package main

import (
    "encoding/binary"
    "fmt"
    "io"
)

func (r *Reader) parseEditions(buf []byte) error {
    pos := 0
    for index := range r.structs {
        if pos+2 > len(buf) {
            return io.ErrUnexpectedEOF
        }
        edition := buf[pos]
        flags := buf[pos+1]
        pos += 2
        if edition > 2 {
            return fmt.Errorf("edition %d out of range", edition)
        }
        r.structs[index].Edition = edition
        if flags&1 != 0 {
            if pos+4 > len(buf) {
                return io.ErrUnexpectedEOF
            }
            r.structs[index].EditionVersion = binary.LittleEndian.Uint32(buf[pos:])
            pos += 4
        }
        if flags&2 != 0 {
            name, err := readShortString(buf, &pos)
            if err != nil {
                return err
            }
            r.structs[index].SourcePack = name
        }
    }
    if pos != len(buf) {
        return fmt.Errorf("edition section trailing bytes")
    }
    return nil
}

func (r *Reader) parseItems(buf []byte) error {
    pos := 0
    for index := range r.structs {
        count, err := readU32(buf, &pos)
        if err != nil {
            return err
        }
        size := r.structs[index].Size
        volume := uint64(size[0]) * uint64(size[1]) * uint64(size[2])
        containers := make([]Container, 0, count)
        for c := uint32(0); c < count; c++ {
            cell, err := readVarint(buf, &pos)
            if err != nil {
                return err
            }
            itemCount, err := readU32(buf, &pos)
            if err != nil {
                return err
            }
            if cell >= volume {
                return fmt.Errorf("container cell out of range")
            }
            items := make([]Item, 0, itemCount)
            for i := uint32(0); i < itemCount; i++ {
                slot, err := readVarint(buf, &pos)
                if err != nil {
                    return err
                }
                id, err := readShortString(buf, &pos)
                if err != nil {
                    return err
                }
                itemCountValue, err := readU16(buf, &pos)
                if err != nil {
                    return err
                }
                damage, err := readU16(buf, &pos)
                if err != nil {
                    return err
                }
                dataLen, err := readVarint(buf, &pos)
                if err != nil {
                    return err
                }
                if pos+int(dataLen) > len(buf) {
                    return io.ErrUnexpectedEOF
                }
                data := append([]byte(nil), buf[pos:pos+int(dataLen)]...)
                pos += int(dataLen)
                items = append(items, Item{Slot: uint32(slot), ID: id, Count: itemCountValue, Damage: damage, Data: data})
            }
            containers = append(containers, Container{Cell: cell, Items: items})
        }
        r.structs[index].Containers = containers
    }
    if pos != len(buf) {
        return fmt.Errorf("items section trailing bytes")
    }
    return nil
}

func readU32(buf []byte, pos *int) (uint32, error) {
    if *pos+4 > len(buf) {
        return 0, io.ErrUnexpectedEOF
    }
    v := binary.LittleEndian.Uint32(buf[*pos:])
    *pos += 4
    return v, nil
}
