# 빌드 및 사전 빌드 라이브러리

SGPK는 독립적인 C++20 정적 라이브러리입니다. 어떤 게임 서버, 플러그인, 외부 구조 도구에도 의존하지 않습니다. 유일한 서드파티 의존성은 miniz(raw deflate / inflate / CRC32, public domain)입니다.

## 소스에서 빌드

```powershell
cd StructGenPack
XMAKE_STATS=false xmake -y
```

산출물:

```text
build/windows/x64/release/sgpk.lib
```

xmake는 패키지 관리로 miniz를 가져옵니다. 정적 라이브러리를 링크할 때는 miniz도 함께 링크해야 합니다(사전 빌드 패키지는 이미 병합됨, 아래 참고).

### 수동 컴파일 (임의의 컴파일러)

```powershell
clang++ -std=c++20 -O2 -Iinclude -c src/*.cpp
# 그런 다음 miniz와 이전 단계의 .o를 링크
```

또는 `src/*.cpp`와 `include/`를 CMake/xmake 프로젝트에 함께 넣습니다. 요구 사항:

- C++20
- 리틀 엔디언 플랫폼(Windows x64 / Linux x64 / macOS ARM64 등 모두 충족)
- 호출자와 동일한 C++ 런타임(MSVC 컴파일러는 `/MD`로 통일)

## 사전 빌드 라이브러리

`prebuilt/windows-x64/`는 v1.5.0의 Windows x64 정적 라이브러리를 제공합니다:

```text
prebuilt/windows-x64/
├── include/sgpk.h + include/sgpk/*.h
├── lib/sgpk.lib             # miniz 병합됨, 자체 포함
├── LICENSE / VERSION / SHA256SUMS
└── README.md                # 링크 예제와 주의 사항
```

- 컴파일러: MSVC / clang-cl(동일 MSVC ABI); 런타임: **/MD**
- 라이브러리 안에 `std::vector` / `std::string` 같은 C++ 객체가 있으므로 호출자는 같은 CRT(/MD)를 사용해야 하며, /MT나 다른 런타임 라이브러리를 섞으면 문제가 생깁니다
- C 프로그램도 링크할 수 있습니다(객체에 `/DEFAULTLIB` 지시어가 있음). C++ 링커 또는 `clang-cl /MD app.c sgpk.lib`를 권장합니다

CMake:

```cmake
add_library(sgpk STATIC IMPORTED)
set_target_properties(sgpk PROPERTIES
    IMPORTED_LOCATION "${SGPK_DIR}/lib/sgpk.lib"
    INTERFACE_INCLUDE_DIRECTORIES "${SGPK_DIR}/include")
target_link_libraries(app PRIVATE sgpk)
```

## 플랫폼과 산출물

| 플랫폼 | 산출물 | 상태 |
|---|---|---|
| Windows x64 (MSVC ABI) | `sgpk.lib` | 사전 빌드 패키지 배포됨 |
| Linux / macOS | `libsgpk.a` | 소스 빌드, 사전 빌드 패키지 미배포 |

플랫폼 간 형식 차이는 없습니다. `.sgpk` 파일은 CPU 아키텍처와 무관하며, 바이트 순서 관련 필드는 모두 리틀 엔디언으로 정의되므로 어느 플랫폼에서 쓴 파일이든 다른 플랫폼에서 읽을 수 있습니다.

## 버전

- 형식 버전: 1.2 (`sgpk_format_major/minor`)
- 라이브러리 버전 문자열: `SGPK 1.5.0`
- 사전 빌드 패키지 버전: `prebuilt/windows-x64/VERSION` 참고

## 사전 빌드 패키지 검증

```text
sha256sum -c prebuilt/windows-x64/SHA256SUMS
```

## 라이선스

MIT, 저장소 루트 [LICENSE](../../LICENSE) 참고; miniz는 public domain / Unlicense입니다.
