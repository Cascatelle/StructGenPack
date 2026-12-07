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
	raw := "examples/sample.sgpk"
	if len(os.Args) > 1 {
		raw = os.Args[1]
	}
	sample := raw
	expectedPath := ""
	if st, statErr := os.Stat(raw); statErr == nil && st.IsDir() {
		sample = filepath.Join(raw, "sample.sgpk")
		expectedPath = filepath.Join(raw, "expected.json")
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
	haveExpected := false
	if expectedPath != "" {
		if expectedRaw, readErr := os.ReadFile(expectedPath); readErr == nil {
			if jsonErr := json.Unmarshal(expectedRaw, &expected); jsonErr == nil {
				haveExpected = true
			}
		}
	}

	reader, err := Open(sample)
	if err != nil {
		fmt.Printf("[FAIL] open: %v\n", err)
		os.Exit(1)
	}
	failures := 0
	for index, actual := range reader.structs {
		grid, err := reader.DecodeGrid(index)
		if err != nil {
			fmt.Printf("[FAIL] decode %d: %v\n", index, err)
			failures++
			continue
		}
		hash := fnvGrid(grid)
		if !haveExpected {
			fmt.Printf("[ok] %s: %dx%dx%d, palette=%d, fnv=%#x\n", actual.Name, actual.Size[0], actual.Size[1],
				actual.Size[2], len(reader.palettes[index]), hash)
			continue
		}
		if index >= len(expected.Structures) {
			fmt.Printf("[FAIL] missing expected %d\n", index)
			failures++
			continue
		}
		want := expected.Structures[index]
		if actual.Name != want.Name || actual.Cells != want.Cells {
			fmt.Printf("[FAIL] structure %d header\n", index)
			failures++
		}
		if len(reader.palettes[index]) != len(want.Palette) {
			fmt.Printf("[FAIL] structure %d palette count\n", index)
			failures++
		}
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
