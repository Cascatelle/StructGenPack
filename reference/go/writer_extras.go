// Go 参考写入器：1.2 的 edition / items 段编码。
package main

import "encoding/binary"

func encodeExtrasRaw(normalized []normalizedStructure) (editionRaw, itemsRaw []byte, anyEdition, anyItems bool) {
anyEdition = false
anyItems = false
for _, structure := range normalized {
    editionFlags := uint8(0)
    if structure.editionVersion != 0 {
        editionFlags |= 1
    }
    if structure.sourcePack != "" {
        editionFlags |= 2
    }
    editionRaw = append(editionRaw, structure.edition, editionFlags)
    if editionFlags&1 != 0 {
        editionRaw = appendU32(editionRaw, structure.editionVersion)
    }
    if editionFlags&2 != 0 {
        editionRaw = appendShortString(editionRaw, structure.sourcePack)
    }
    anyEdition = anyEdition || structure.edition != 0 || editionFlags != 0

    itemsRaw = appendU32(itemsRaw, uint32(len(structure.containers)))
    for _, container := range structure.containers {
        itemsRaw = appendVarint(itemsRaw, uint32(container.Cell))
        itemsRaw = appendU32(itemsRaw, uint32(len(container.Items)))
        for _, item := range container.Items {
            itemsRaw = appendVarint(itemsRaw, item.Slot)
            itemsRaw = appendShortString(itemsRaw, item.ID)
            var countBuf [2]byte
            binary.LittleEndian.PutUint16(countBuf[:], item.Count)
            itemsRaw = append(itemsRaw, countBuf[:]...)
            binary.LittleEndian.PutUint16(countBuf[:], item.Damage)
            itemsRaw = append(itemsRaw, countBuf[:]...)
            itemsRaw = appendVarint(itemsRaw, uint32(len(item.Data)))
            itemsRaw = append(itemsRaw, item.Data...)
        }
    }
    anyItems = anyItems || len(structure.containers) > 0
}

    return editionRaw, itemsRaw, anyEdition, anyItems
}
