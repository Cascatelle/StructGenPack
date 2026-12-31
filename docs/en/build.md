# Building and Prebuilt Libraries

SGPK is a standalone C++20 static library: it does not depend on any game server, plugin, or external structure tool.
Its only third-party dependency is miniz (raw deflate / inflate / CRC32, public domain).

## Building from Source

```powershell
cd StructGenPack
XMAKE_STATS=false xmake -y
```

Output:

```text
build/windows/x64/release/sgpk.lib
```

xmake pulls miniz via package management; when linking the static library you also need to link miniz (the prebuilt package already merges it, see below).

### Manual Compilation (Any Compiler)

```powershell
clang++ -std=c++20 -O2 -Iinclude -c src/*.cpp
# then link miniz and the .o files from the previous step
```

Or add `src/*.cpp` and `include/` together to your CMake/xmake project. Requirements:

- C++20
- Little-endian platform (Windows x64 / Linux x64 / macOS ARM64, etc. all qualify)
- A C++ runtime matching the caller's (MSVC compiler users should uniformly use `/MD`)

## Prebuilt Library

`prebuilt/windows-x64/` provides the v1.5.0 Windows x64 static library:

```text
prebuilt/windows-x64/
├── include/sgpk.h + include/sgpk/*.h
├── lib/sgpk.lib             # miniz merged in, self-contained
├── LICENSE / VERSION / SHA256SUMS
└── README.md                # linking example and notes
```

- Compiler: MSVC / clang-cl (same MSVC ABI); runtime: **/MD**
- The library contains C++ objects such as `std::vector` / `std::string`; the caller must use the same CRT (/MD);
  mixing /MT or a different runtime library will cause problems
- C programs can also link it (the object files carry `/DEFAULTLIB` directives); using a C++ linker or
  `clang-cl /MD app.c sgpk.lib` is recommended

CMake:

```cmake
add_library(sgpk STATIC IMPORTED)
set_target_properties(sgpk PROPERTIES
    IMPORTED_LOCATION "${SGPK_DIR}/lib/sgpk.lib"
    INTERFACE_INCLUDE_DIRECTORIES "${SGPK_DIR}/include")
target_link_libraries(app PRIVATE sgpk)
```

## Platforms and Artifacts

| Platform | Artifact | Status |
|---|---|---|
| Windows x64 (MSVC ABI) | `sgpk.lib` | Prebuilt package published |
| Linux / macOS | `libsgpk.a` | Built from source; no prebuilt package published |

There are no format differences across platforms: the fields of `.sgpk` files are defined little-endian independently of CPU architecture and byte order, so files written on any platform can be read by others.

## Versions

- Format version: 1.2 (`sgpk_format_major/minor`)
- Library version string: `SGPK 1.5.0`
- Prebuilt package version: see `prebuilt/windows-x64/VERSION`

## Verifying the Prebuilt Package

```text
sha256sum -c prebuilt/windows-x64/SHA256SUMS
```

## License

MIT, see [LICENSE](../../LICENSE) in the repository root; miniz is public domain / Unlicense.
