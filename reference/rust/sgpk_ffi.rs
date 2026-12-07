// SGPK 的 Rust 参考用法：直接绑定 C ABI 静态库（不依赖任何 crate）。
//
// 构建（Windows x64，先 xmake 产出 sgpk.lib）：
//   rustc -O sgpk_ffi.rs -o sgpk_ffi.exe \
//     -L native=<project>/build/windows/x64/release \
//     -L native=<xmake>/packages/m/miniz/3.1.1/<hash>/lib \
//     -l static=sgpk -l static=miniz
//
// 运行（读取校验 + 写入往返）：
//   ./sgpk_ffi.exe conformance

use std::ffi::{c_void, CStr, CString};
use std::os::raw::{c_char, c_int};

#[repr(C)]
struct StructureInfo {
    name: *const c_char,
    min: [i32; 3],
    size: [i32; 3],
    cells: u64,
    chunks: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct SgpkState {
    key: *const c_char,
    value: *const c_char,
    kind: u8,
}

#[repr(C)]
struct PaletteItem {
    name: *const c_char,
    state_count: u32,
    states: *const SgpkState,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct SgpkLiquid {
    cell: u32,
    palette_id: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct SgpkBlockEntity {
    cell: u64,
    nbt: *const u8,
    nbt_size: u32,
}

#[repr(C)]
struct StructureInput {
    name: *const c_char,
    min: [i32; 3],
    size: [i32; 3],
    palette_count: u32,
    palette: *const PaletteItem,
    grid: *const i32,
    liquid_count: u32,
    liquids: *const SgpkLiquid,
    block_entity_count: u32,
    block_entities: *const SgpkBlockEntity,
}

extern "C" {
    fn sgpk_open(path: *const c_char, out_error: *mut *const c_char) -> *mut c_void;
    fn sgpk_close(reader: *mut c_void);
    fn sgpk_last_error(reader: *const c_void) -> *const c_char;
    fn sgpk_structure_count(reader: *const c_void) -> usize;
    fn sgpk_structure_at(reader: *const c_void, index: usize, out: *mut StructureInfo) -> c_int;
    fn sgpk_palette_count(reader: *const c_void, structure_index: usize) -> usize;
    fn sgpk_palette_at(reader: *const c_void, structure_index: usize, palette_index: usize,
                       out: *mut PaletteItem) -> c_int;
    fn sgpk_liquid_count(reader: *const c_void, structure_index: usize) -> usize;
    fn sgpk_liquid_at(reader: *const c_void, structure_index: usize, index: usize,
                      out: *mut SgpkLiquid) -> c_int;
    fn sgpk_block_entity_count(reader: *const c_void, structure_index: usize) -> usize;
    fn sgpk_block_entity_at(reader: *const c_void, structure_index: usize, index: usize,
                            out: *mut SgpkBlockEntity) -> c_int;
    fn sgpk_decode_grid(reader: *const c_void, index: usize, out: *mut i32) -> c_int;
    fn sgpk_writer_create(path: *const c_char, out_error: *mut *const c_char) -> *mut c_void;
    fn sgpk_writer_add(writer: *mut c_void, input: *const StructureInput,
                       out_error: *mut *const c_char) -> c_int;
    fn sgpk_writer_finish(writer: *mut c_void, out_error: *mut *const c_char) -> c_int;
    fn sgpk_writer_destroy(writer: *mut c_void);
    fn sgpk_writer_bytes(writer: *const c_void) -> u64;
    fn sgpk_format_major() -> u32;
    fn sgpk_format_minor() -> u32;
}

fn fnv_grid(grid: &[i32]) -> u64 {
    let mut hash: u64 = 1469598103934665603;
    for cell in grid {
        let raw = *cell as u32;
        for byte in 0..4 {
            hash ^= ((raw >> (8 * byte)) & 0xFF) as u64;
            hash = hash.wrapping_mul(1099511628211);
        }
    }
    hash
}

fn c_str(ptr: *const c_char) -> String {
    if ptr.is_null() {
        return String::new();
    }
    unsafe { CStr::from_ptr(ptr).to_string_lossy().into_owned() }
}

fn last_error(error: *const c_char) -> String {
    c_str(error)
}

/// 从 reader 拷出一个结构（名字/网格/调色板/附加层/方块实体）。
struct OwnedStructure {
    name: CString,
    min: [i32; 3],
    size: [i32; 3],
    palette: Vec<CString>,
    states: Vec<(CString, CString, u8)>,
    state_ranges: Vec<(usize, usize)>,
    grid: Vec<i32>,
    liquids: Vec<SgpkLiquid>,
    entities: Vec<(u64, Vec<u8>)>,
}

fn read_structure(reader: *mut c_void, index: usize) -> Option<OwnedStructure> {
    let mut info = StructureInfo { name: std::ptr::null(), min: [0; 3], size: [0; 3], cells: 0, chunks: 0 };
    if unsafe { sgpk_structure_at(reader, index, &mut info) } != 0 {
        return None;
    }
    let volume = (info.size[0] * info.size[1] * info.size[2]) as usize;
    let mut grid = vec![0i32; volume];
    if unsafe { sgpk_decode_grid(reader, index, grid.as_mut_ptr()) } != 0 {
        return None;
    }
    let palette_count = unsafe { sgpk_palette_count(reader, index) };
    let mut palette = Vec::new();
    let mut states = Vec::new();
    let mut state_ranges = Vec::new();
    for p in 0..palette_count {
        let mut item = PaletteItem { name: std::ptr::null(), state_count: 0, states: std::ptr::null() };
        if unsafe { sgpk_palette_at(reader, index, p, &mut item) } != 0 {
            return None;
        }
        palette.push(CString::new(c_str(item.name)).ok()?);
        let start = states.len();
        for s in 0..item.state_count as usize {
            let state = unsafe { std::slice::from_raw_parts(item.states.add(s), 1) }[0];
            states.push((
                CString::new(c_str(state.key)).ok()?,
                CString::new(c_str(state.value)).ok()?,
                state.kind,
            ));
        }
        state_ranges.push((start, states.len()));
    }
    let mut liquids = Vec::new();
    for i in 0..unsafe { sgpk_liquid_count(reader, index) } {
        let mut liquid = SgpkLiquid { cell: 0, palette_id: 0 };
        if unsafe { sgpk_liquid_at(reader, index, i, &mut liquid) } != 0 {
            return None;
        }
        liquids.push(liquid);
    }
    let mut entities = Vec::new();
    for i in 0..unsafe { sgpk_block_entity_count(reader, index) } {
        let mut entity = SgpkBlockEntity { cell: 0, nbt: std::ptr::null(), nbt_size: 0 };
        if unsafe { sgpk_block_entity_at(reader, index, i, &mut entity) } != 0 {
            return None;
        }
        let blob = if entity.nbt.is_null() || entity.nbt_size == 0 {
            Vec::new()
        } else {
            unsafe { std::slice::from_raw_parts(entity.nbt, entity.nbt_size as usize) }.to_vec()
        };
        entities.push((entity.cell, blob));
    }
    Some(OwnedStructure {
        name: CString::new(c_str(info.name)).ok()?,
        min: info.min,
        size: info.size,
        palette,
        states,
        state_ranges,
        grid,
        liquids,
        entities,
    })
}

fn roundtrip(reader: *mut c_void, out_path: &str) -> usize {
    let count = unsafe { sgpk_structure_count(reader) };
    let mut failures = 0usize;

    // 读出的结构
    let mut owned = Vec::new();
    for index in 0..count {
        match read_structure(reader, index) {
            Some(structure) => owned.push(structure),
            None => {
                eprintln!("[FAIL] read structure {index}");
                failures += 1;
            }
        }
    }

    // 写入
    let out_c = CString::new(out_path.to_string()).unwrap();
    let mut error: *const c_char = std::ptr::null();
    let writer = unsafe { sgpk_writer_create(out_c.as_ptr(), &mut error) };
    if writer.is_null() {
        eprintln!("[FAIL] writer_create: {}", last_error(error));
        return failures + 1;
    }
    for structure in &owned {
        let mut state_buffers: Vec<Vec<SgpkState>> = Vec::new();
        for (p, _) in structure.palette.iter().enumerate() {
            let (start, end) = structure.state_ranges[p];
            state_buffers.push(
                structure.states[start..end]
                    .iter()
                    .map(|(key, value, kind)| SgpkState {
                        key: key.as_ptr(),
                        value: value.as_ptr(),
                        kind: *kind,
                    })
                    .collect(),
            );
        }
        let palette_items: Vec<PaletteItem> = (0..structure.palette.len())
            .map(|p| PaletteItem {
                name: structure.palette[p].as_ptr(),
                state_count: state_buffers[p].len() as u32,
                states: if state_buffers[p].is_empty() { std::ptr::null() } else { state_buffers[p].as_ptr() },
            })
            .collect();
        let liquid_vec: Vec<SgpkLiquid> = structure.liquids.clone();
        let entity_vec: Vec<SgpkBlockEntity> = structure
            .entities
            .iter()
            .map(|(cell, blob)| SgpkBlockEntity {
                cell: *cell,
                nbt: if blob.is_empty() { std::ptr::null() } else { blob.as_ptr() },
                nbt_size: blob.len() as u32,
            })
            .collect();
        let input = StructureInput {
            name: structure.name.as_ptr(),
            min: structure.min,
            size: structure.size,
            palette_count: palette_items.len() as u32,
            palette: palette_items.as_ptr(),
            grid: structure.grid.as_ptr(),
            liquid_count: liquid_vec.len() as u32,
            liquids: if liquid_vec.is_empty() { std::ptr::null() } else { liquid_vec.as_ptr() },
            block_entity_count: entity_vec.len() as u32,
            block_entities: if entity_vec.is_empty() { std::ptr::null() } else { entity_vec.as_ptr() },
        };
        if unsafe { sgpk_writer_add(writer, &input, &mut error) } != 0 {
            eprintln!("[FAIL] writer_add: {}", last_error(error));
            failures += 1;
        }
    }
    if unsafe { sgpk_writer_finish(writer, &mut error) } != 0 {
        eprintln!("[FAIL] writer_finish: {}", last_error(error));
        failures += 1;
    } else {
        println!("[ok] wrote {out_path}: {} B", unsafe { sgpk_writer_bytes(writer) });
    }
    unsafe { sgpk_writer_destroy(writer) };

    // 回读，和原始哈希对比
    let mut verify_error: *const c_char = std::ptr::null();
    let written = unsafe { sgpk_open(out_c.as_ptr(), &mut verify_error) };
    if written.is_null() {
        eprintln!("[FAIL] reopen: {}", last_error(verify_error));
        return failures + 1;
    }
    if unsafe { sgpk_structure_count(written) } != count {
        eprintln!("[FAIL] structure count changed");
        failures += 1;
    }
    for (index, structure) in owned.iter().enumerate() {
        let mut info = StructureInfo { name: std::ptr::null(), min: [0; 3], size: [0; 3], cells: 0, chunks: 0 };
        let mut grid = vec![0i32; structure.grid.len()];
        if unsafe { sgpk_structure_at(written, index, &mut info) } != 0
            || unsafe { sgpk_decode_grid(written, index, grid.as_mut_ptr()) } != 0
        {
            eprintln!("[FAIL] decode written structure {index}");
            failures += 1;
            continue;
        }
        if fnv_grid(&grid) != fnv_grid(&structure.grid) {
            eprintln!("[FAIL] grid hash changed for {}", c_str(info.name));
            failures += 1;
        }
    }
    unsafe { sgpk_close(written) };
    failures
}

fn main() {
    let raw = std::env::args().nth(1).unwrap_or_else(|| "examples/sample.sgpk".into());
    let path = std::path::Path::new(&raw);
    let (sample, expected_path) = if path.is_dir() {
        (path.join("sample.sgpk"), Some(path.join("expected.txt")))
    } else {
        (path.to_path_buf(), None)
    };
    let sample_c = CString::new(sample.to_string_lossy().to_string()).unwrap();

    let expected: Vec<(String, u64)> = expected_path
        .filter(|candidate| candidate.exists())
        .and_then(|candidate| std::fs::read_to_string(candidate).ok())
        .map(|text| {
            text.lines()
                .filter_map(|line| {
                    let parts: Vec<&str> = line.split_whitespace().collect();
                    if parts.len() < 6 {
                        return None;
                    }
                    let hash = u64::from_str_radix(parts[5].trim_start_matches("0x"), 16).ok()?;
                    Some((parts[0].to_string(), hash))
                })
                .collect()
        })
        .unwrap_or_default();

    let mut error: *const c_char = std::ptr::null();
    let reader = unsafe { sgpk_open(sample_c.as_ptr(), &mut error) };
    if reader.is_null() {
        eprintln!("[FAIL] open: {}", last_error(error));
        std::process::exit(1);
    }

    let mut failures = 0usize;
    let count = unsafe { sgpk_structure_count(reader) };
    println!("structures: {count}, format {}.{}", unsafe { sgpk_format_major() }, unsafe {
        sgpk_format_minor()
    });
    for index in 0..count {
        let mut info = StructureInfo { name: std::ptr::null(), min: [0; 3], size: [0; 3], cells: 0, chunks: 0 };
        if unsafe { sgpk_structure_at(reader, index, &mut info) } != 0 {
            failures += 1;
            continue;
        }
        let name = c_str(info.name);
        let volume = (info.size[0] * info.size[1] * info.size[2]) as usize;
        let mut grid = vec![0i32; volume];
        if unsafe { sgpk_decode_grid(reader, index, grid.as_mut_ptr()) } != 0 {
            eprintln!("[FAIL] decode: {}", c_str(unsafe { sgpk_last_error(reader) }));
            failures += 1;
            continue;
        }
        let hash = fnv_grid(&grid);
        if expected.is_empty() {
            println!("  [ok] {name}: {} cells, grid hash {hash:#018x}", grid.len());
        } else {
            match expected.get(index) {
                Some((want_name, want_hash)) if want_name == &name && *want_hash == hash => {
                    println!("  [ok] {name}: {} cells, grid hash {hash:#018x}", grid.len());
                }
                _ => {
                    eprintln!("[FAIL] {name}: hash {hash:#018x}");
                    failures += 1;
                }
            }
        }
    }

    let out_path = std::env::args().nth(2).unwrap_or_else(|| "rt_rust.sgpk".into());
    failures += roundtrip(reader, &out_path);
    unsafe { sgpk_close(reader) };
    if failures == 0 {
        println!("[ok] Rust FFI reader+writer passed");
    } else {
        eprintln!("[FAIL] {failures} checks failed");
        std::process::exit(1);
    }
}
