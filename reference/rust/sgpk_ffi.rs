// SGPK 的 Rust 参考用法：直接绑定 C ABI 静态库（不依赖任何 crate）。
//
// 构建（Windows x64，先由 xmake 产出 sgpk.lib）：
//   rustc -O sgpk_ffi.rs -o sgpk_ffi.exe \
//     -L native=<project>/build/windows/x64/release \
//     -L native=<xmake>/packages/m/miniz/3.1.1/<hash>/lib \
//     -l static=sgpk -l static=miniz
//
// 运行：
//   ./sgpk_ffi.exe tools/sgpk-lib/conformance

use std::ffi::{c_void, CStr};
use std::os::raw::{c_char, c_int};

#[repr(C)]
struct StructureInfo {
    name: *const c_char,
    min: [i32; 3],
    size: [i32; 3],
    cells: u64,
    chunks: u32,
}

extern "C" {
    fn sgpk_open(path: *const c_char, out_error: *mut *const c_char) -> *mut c_void;
    fn sgpk_close(reader: *mut c_void);
    fn sgpk_last_error(reader: *const c_void) -> *const c_char;
    fn sgpk_structure_count(reader: *const c_void) -> usize;
    fn sgpk_structure_at(reader: *const c_void, index: usize, out: *mut StructureInfo) -> c_int;
    fn sgpk_decode_grid(reader: *const c_void, index: usize, out: *mut i32) -> c_int;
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

fn main() {
    let root = std::env::args().nth(1).unwrap_or_else(|| "tools/sgpk-lib/conformance".into());
    let sample = format!("{root}/sample.sgpk");
    let sample_c = std::ffi::CString::new(sample.clone()).unwrap();

    let expected: Vec<(String, u64)> = std::fs::read_to_string(format!("{root}/expected.txt"))
        .expect("read expected.txt")
        .lines()
        .filter_map(|line| {
            let parts: Vec<&str> = line.split_whitespace().collect();
            if parts.len() < 6 {
                return None;
            }
            let hash = u64::from_str_radix(parts[5].trim_start_matches("0x"), 16).ok()?;
            Some((parts[0].to_string(), hash))
        })
        .collect();

    let mut error: *const c_char = std::ptr::null();
    let reader = unsafe { sgpk_open(sample_c.as_ptr(), &mut error) };
    if reader.is_null() {
        eprintln!("[FAIL] open: {}", c_str(error));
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

    unsafe { sgpk_close(reader) };
    if failures == 0 {
        println!("[ok] Rust FFI reader passed");
    } else {
        eprintln!("[FAIL] {failures} checks failed");
        std::process::exit(1);
    }
}
