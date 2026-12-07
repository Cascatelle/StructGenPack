// SGPK 的 Go 参考解析器入口：对拍 conformance/expected.json。
//
//	go run . <conformance_dir>
//
// 本机没有 Go 工具链，这段实现尚未实跑；逻辑与 Python/JS 参考实现一致。
package main

import (
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
)

func main() {
	if len(os.Args) > 1 && os.Args[1] == "write" {
		if len(os.Args) != 4 {
			fmt.Println("usage: go run . write <in.sgpk> <out.sgpk>")
			os.Exit(2)
		}
		if err := runWrite(os.Args[2], os.Args[3]); err != nil {
			fmt.Printf("[FAIL] %v\n", err)
			os.Exit(1)
		}
		return
	}
	root := "tools/sgpk-lib/conformance"
	if len(os.Args) > 1 {
		root = os.Args[1]
	}
	expectedRaw, err := os.ReadFile(filepath.Join(root, "expected.json"))
	if err != nil {
		fmt.Printf("[FAIL] %v\n", err)
		os.Exit(1)
	}
	var expected struct {
		Structures []struct {
			Name        string        `json:"name"`
			Min         [3]int32      `json:"min"`
			Size        [3]int32      `json:"size"`
			Cells       uint64        `json:"cells"`
			Palette     []PaletteItem `json:"palette"`
			GridFNV1a64 string        `json:"grid_fnv1a64"`
		} `json:"structures"`
	}
	if err := json.Unmarshal(expectedRaw, &expected); err != nil {
		fmt.Printf("[FAIL] %v\n", err)
		os.Exit(1)
	}

	reader, err := Open(filepath.Join(root, "sample.sgpk"))
	if err != nil {
		fmt.Printf("[FAIL] open: %v\n", err)
		os.Exit(1)
	}
	failures := 0
	for index, want := range expected.Structures {
		if index >= len(reader.structs) {
			fmt.Printf("[FAIL] missing structure %d\n", index)
			failures++
			continue
		}
		actual := reader.structs[index]
		if actual.Name != want.Name || actual.Cells != want.Cells {
			fmt.Printf("[FAIL] structure %d header\n", index)
			failures++
		}
		if len(reader.palettes[index]) != len(want.Palette) {
			fmt.Printf("[FAIL] structure %d palette count\n", index)
			failures++
		}
		grid, err := reader.DecodeGrid(index)
		if err != nil {
			fmt.Printf("[FAIL] decode %d: %v\n", index, err)
			failures++
			continue
		}
		hash := fnvGrid(grid)
		var parsed uint64
		fmt.Sscanf(want.GridFNV1a64, "0x%x", &parsed)
		if hash != parsed {
			fmt.Printf("[FAIL] %s hash %#x != %s\n", actual.Name, hash, want.GridFNV1a64)
			failures++
		} else {
			fmt.Printf("[ok] %s: grid hash matches\n", actual.Name)
		}
	}
	if failures == 0 {
		fmt.Println("[ok] Go reference reader passed")
		return
	}
	fmt.Printf("[FAIL] %d checks failed\n", failures)
	os.Exit(1)
}
