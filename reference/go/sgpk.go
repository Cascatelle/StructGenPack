// SGPK 的 Go 参考解析器：类型与小工具。
//
//	go run . <conformance_dir>
//
// 本机没有 Go 工具链，这段实现尚未实跑；逻辑与 Python/JS 参考实现一致。
package main

import (
	"encoding/binary"
	"io"
)

const (
	headerSize  = 64
	sectionSize = 40
	chunkSize   = 16
	chunkCells  = chunkSize * chunkSize * chunkSize
)

type State struct {
	Key   string `json:"key"`
	Value string `json:"value"`
	Type  uint8  `json:"type"`
}

type PaletteItem struct {
	Name   string  `json:"name"`
	States []State `json:"states"`
}

type ChunkRef struct {
	CX, CY, CZ int32
	Pack, Off  uint32
}

type Item struct {
	Slot   uint32
	ID     string
	Count  uint16
	Damage uint16
	Data   []byte
}

type Container struct {
	Cell  uint64
	Items []Item
}

type Structure struct {
	Name           string
	Min            [3]int32
	Size           [3]int32
	Cells          uint64
	Flags          uint8
	Flat           ChunkRef
	Chunks         []ChunkRef
	Edition        uint8
	EditionVersion uint32
	SourcePack     string
	Containers     []Container
}

type Reader struct {
	data     []byte
	packs    [][]byte
	palettes [][]PaletteItem
	structs  []Structure
}

func readVarint(buf []byte, pos *int) (uint64, error) {
	var value uint64
	var shift uint
	for {
		if *pos >= len(buf) {
			return 0, io.ErrUnexpectedEOF
		}
		b := buf[*pos]
		*pos++
		value |= uint64(b&0x7f) << shift
		if b&0x80 == 0 {
			return value, nil
		}
		shift += 7
	}
}

func readU16(buf []byte, pos *int) (uint16, error) {
	if *pos+2 > len(buf) {
		return 0, io.ErrUnexpectedEOF
	}
	v := binary.LittleEndian.Uint16(buf[*pos:])
	*pos += 2
	return v, nil
}

func readShortString(buf []byte, pos *int) (string, error) {
	length, err := readU16(buf, pos)
	if err != nil {
		return "", err
	}
	if *pos+int(length) > len(buf) {
		return "", io.ErrUnexpectedEOF
	}
	s := string(buf[*pos : *pos+int(length)])
	*pos += int(length)
	return s, nil
}

func floor16(v int32) int32 {
	if v >= 0 {
		return v / 16
	}
	return -((-v + 15) / 16)
}
