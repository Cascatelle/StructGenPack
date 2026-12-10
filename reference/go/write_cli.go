// Go 写入模式：读入 .sgpk 再写回一份，并回读校验网格哈希。
//
//	go run . write conformance/sample.sgpk build/writers/rust.sgpk
package main

import (
	"fmt"
	"os"
)

func runWrite(inPath, outPath string) error {
	reader, err := Open(inPath)
	if err != nil {
		return fmt.Errorf("open %s: %w", inPath, err)
	}
	structures := make([]WriterStructure, 0, len(reader.structs))
	for index, info := range reader.structs {
		grid, err := reader.DecodeGrid(index)
		if err != nil {
			return fmt.Errorf("decode %d: %w", index, err)
		}
		palette := make([]WriterPaletteItem, 0, len(reader.palettes[index]))
		for _, item := range reader.palettes[index] {
			states := make([]WriterState, 0, len(item.States))
			for _, state := range item.States {
				states = append(states, WriterState{Key: state.Key, Value: state.Value, Type: state.Type})
			}
			palette = append(palette, WriterPaletteItem{Name: item.Name, States: states})
		}
		structures = append(structures, WriterStructure{
			Name: info.Name, Min: info.Min, Size: info.Size, Palette: palette, Grid: grid,
			Edition: info.Edition, EditionVersion: info.EditionVersion, SourcePack: info.SourcePack,
			Containers: info.Containers,
		})
	}
	size, err := WriteSgpk(outPath, structures)
	if err != nil {
		return fmt.Errorf("write %s: %w", outPath, err)
	}
	fmt.Printf("[ok] wrote %s: %d B, %d structure(s)\n", outPath, size, len(structures))

	written, err := Open(outPath)
	if err != nil {
		return fmt.Errorf("reopen %s: %w", outPath, err)
	}
	if len(written.structs) != len(structures) {
		return fmt.Errorf("structure count changed: %d != %d", len(written.structs), len(structures))
	}
	for index := range structures {
		want, err := reader.DecodeGrid(index)
		if err != nil {
			return err
		}
		got, err := written.DecodeGrid(index)
		if err != nil {
			return err
		}
		if fnvGrid(want) != fnvGrid(got) {
			return fmt.Errorf("grid hash changed for %s", structures[index].Name)
		}
	}
	fmt.Println("[ok] Go writer roundtrip passed")
	_ = os.Stdout.Sync()
	return nil
}
