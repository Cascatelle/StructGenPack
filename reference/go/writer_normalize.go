// Go 参考写入器：结构规范化（调色板重排 + 校验）。
package main

import "fmt"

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
    for _, container := range structure.Containers {
        if container.Cell >= uint64(volume) {
            return normalizedStructure{}, fmt.Errorf("container cell out of range")
        }
        for _, item := range container.Items {
            if item.ID == "" {
                return normalizedStructure{}, fmt.Errorf("item id is empty")
            }
        }
    }
    return normalizedStructure{
        name: structure.Name, min: structure.Min, size: size,
        palette: ordered, grid: out,
        liquids: structure.Liquids, entities: structure.BlockEntities,
        edition: structure.Edition, editionVersion: structure.EditionVersion,
        sourcePack: structure.SourcePack, containers: structure.Containers,
    }, nil
}

