# StructGenPack（SGPK）

[简体中文](README.md) | [English](README.en.md) | [日本語](README.ja.md) | **한국어**

SGPK는 **Minecraft 프로젝션 및 구조물**을 위한 단일 파일 저장 형식입니다. 하나의 파일에 여러 구조를 담을 수 있고, 섹션 단위로 압축되며, 단일 구조의 크기는 64비트 카운트와 메모리의 한계에만 좌우됩니다. 또한 Minecraft 서버 구현에 의존하지 않는 C++ 정적 라이브러리와 안정적인 C ABI를 제공하여, C / C++ / Python / JavaScript / Rust / Go에서 모두 같은 `.sgpk` 파일을 읽고 쓸 수 있습니다.

이 프로젝트는 **독립 라이브러리**입니다. 어떤 게임 서버, 플러그인, 외부 구조 도구에도 의존하지 않으며 **MIT License**를 따릅니다. 형식 규격과 구현은 모두 이 프로젝트 자체의 것입니다.

## 예제

`.sgpk` 쓰기 (C ABI, 전체 예제는 [C ABI 레퍼런스](docs/ko/api-c.md) 참고):

```c
sgpk_structure_input input = {0};
input.name = "demo";
input.size[0] = 2; input.size[1] = 1; input.size[2] = 2;
input.palette_count = 2;
input.palette = palette;   /* palette[0]은 기본 블록(공기)이어야 함 */
input.grid = grid;         /* x·sizeY·sizeZ + y·sizeZ + z, -1 = 기본값 */

const char* error = NULL;
sgpk_writer* writer = sgpk_writer_create("demo.sgpk", &error);
sgpk_writer_add(writer, &input, &error);
sgpk_writer_finish(writer, &error);
sgpk_writer_destroy(writer);
```

읽기 (구조 전체를 한 번에 가져오며, 단계별 임의 접근도 가능):

```c
sgpk_structure_data data;
if (sgpk_load("demo.sgpk", 0, &data, &error) == 0) {
    /* data.info / data.palette / data.grid / data.liquids / data.block_entities */
    sgpk_free_structure(&data);
}
```

## 구성

| 부분 | 내용 |
|---|---|
| 형식 규격 | [docs/ko/format.md](docs/ko/format.md): 파일 레이아웃, manifest, 팔레트, 청크 레코드, 팩과 섹션 |
| C++ 라이브러리 | `include/sgpk/` + `src/` (C++20, 표준 라이브러리와 miniz에만 의존) |
| C ABI | `include/sgpk.h`: 읽기, 쓰기, 일괄 읽기, 콘텐츠 마스크, edition/items, 부가 레이어/블록 엔티티 |
| 다국어 | `reference/`: Python / JavaScript / Rust / Go 참조 읽기·쓰기 구현 |
| 사전 빌드 라이브러리 | `prebuilt/windows-x64/`: 자체 포함 `sgpk.lib` + 헤더 + 체크섬 |

## 여기서 시작하기

- [빌드 및 사전 빌드 라이브러리](docs/ko/build.md): xmake 빌드, CMake/MSVC 링크, 사전 빌드 패키지 사용법
- [형식 규격](docs/ko/format.md): 파서를 직접 구현하거나 파일을 검사할 때 참고
- [C ABI 레퍼런스](docs/ko/api-c.md): 모든 함수, 소유권 규칙, 오류 처리
- [C++ API](docs/ko/api-cpp.md): `writeSgpk` / `Reader` / 데이터 구조
- [다국어 바인딩](docs/ko/bindings.md): Python / JS / Rust / Go 읽기·쓰기 예제

## 이 사이트의 내용

- **가이드**: [빌드](docs/ko/build.md) · [다국어 바인딩](docs/ko/bindings.md)
- **레퍼런스**: [형식 규격](docs/ko/format.md) · [C ABI](docs/ko/api-c.md) · [C++ API](docs/ko/api-cpp.md)
- **예제**: [examples/sample.sgpk](examples/sample.sgpk) (두 구조, 오프셋 구조 포함)
- **문서 색인**: [docs/ko/README.md](docs/ko/README.md)

## SGPK를 쓰는 이유 (`.mcstructure` / `.litematic` 비교)

SGPK는 "또 하나의 NBT 구조 파일"이 아니라 **프로젝션 라이브러리, 변환 도구, 언어 간 서비스**를 위해 설계된 컨테이너 형식입니다. 아래에서 형식 메커니즘별로 항목을 비교합니다. `.mcstructure`는 베드락 에디션의 구조 블록/구조 명령이 사용하는 형식이고, `.litematic`은 Java 에디션의 구조 저장 형식입니다.

### 개요

| 차원 | SGPK | `.mcstructure` | `.litematic` |
|---|---|---|---|
| 대상 버전 | Java / 베드락 (구조 수준 `edition` 섹션) | 베드락 전용 | Java 전용 |
| 파일 구성 | 단일 파일 **다중 구조** + 구조 수준 메타데이터 | 단일 구조 | 단일 schematic, 다중 region |
| 압축 | 팩별 독립 raw deflate + 청크 레코드 모드 선택 | 비압축 NBT | 파일 전체 gzip |
| 임의 접근 | manifest가 청크 bitmap / pack 오프셋 기록; 구조별 디코딩 | NBT 전체를 반드시 파싱 | 파일 전체를 압축 해제하고 NBT 파싱 |
| 무결성 | header CRC + 섹션별 CRC32 | 내장 섹션 수준 검증 없음 | 파일 전체 gzip CRC |
| 단일 구조 규모 | 64비트 셀 수, 메모리 한계만 존재 | 구조 블록 저장 상한 제약(64×256×64 수준) | Java 힙과 파일 전체 파싱의 제약 |
| 블록 엔티티/아이템 | 원시 BE NBT + 선택적 구조화 `items` 섹션 | `block_position_data` | `TileEntities` |
| 액체 | 독립 부가 레이어 섹션(type 6) | `block_indices` 두 번째 레이어 | 블록 상태(예: `waterlogged`) |
| 호출 인터페이스 | 안정적 C ABI + C++ 라이브러리 + 다국어 참조 구현 | NBT 자체 파싱 | NBT 자체 파싱 |
| 규격/라이선스 | 독립 규격과 구현, MIT | 베드락 내부 형식, 커뮤니티 문서 | Java 커뮤니티 구조 형식 |

### 1. 단일 파일 다중 구조와 구조 수준 메타데이터

`.mcstructure`는 베드락 에디션의 네이티브 구조 데이터이며 구조 블록 내보내기 제약이 있습니다. `.litematic`은 여러 region을 가질 수 있지만 모두 하나의 schematic에 속하며, "파일마다 독립된 버전 에디션/아이템/블록 엔티티"라는 계층은 없습니다.

SGPK의 manifest는 구조별로 `name` / `min` / `size` / `cells` / `flags` / 청크 인덱스를 기록하며, 1.2부터는 구조 수준 `edition`(Java/베드락), `editionVersion`, 원본 팩 이름도 있습니다. 하나의 파일이 독립적인 구조를 동시에 담을 수 있고, 읽는 쪽은 구조별로 디코딩하므로 다른 구조의 블록이나 부가 데이터를 신경 쓸 필요가 없습니다.

### 2. 압축: 섹션 단위 deflate + 데이터 의존 모드

- `.mcstructure`는 **비압축 NBT**이며, 각 셀은 팔레트 인덱스를 담은 32비트 정수로 저장됩니다. 크기는 셀 수에 비례해 선형으로 증가합니다.
- `.litematic`은 **파일 전체 gzip**이라 압축 전에 모든 region의 NBT를 풀어야 하고, 압축률은 gzip이 전체 바이트 스트림을 매칭하는 능력에 의존합니다.
- SGPK 쓰기 쪽은 비압축 바이트 수를 기준으로 자동 분할(기본 1 MiB)하며 **각 팩을 독립 raw deflate**합니다. 팩 내부는 16³ 청크 단위로 데이터 형태에 따라 균일, 로컬 팔레트 비트 패킹, 선형 RLE, 컬럼 RLE, 팩 내 참조, 희소 목록, 전역 팔레트 비트 패킹, 구조 수준 전체 비트 패킹 폴백 중 선택합니다.

따라서 반복, 희소, 박층, 계층 구조에는 SGPK가 "파일 전체 gzip"보다 보통 더 작습니다. 고엔트로피 데이터에서는 결국 deflate 계열 압축이므로 최대 gzip과 비슷한 수준이며, 형식이 압축률이 항상 더 높다고 보장하지는 않습니다.

### 3. 더 세밀한 무결성 검증

`.mcstructure`의 NBT에는 섹션 수준 검증이 없고, `.litematic`에는 gzip 자체의 파일 전체 CRC만 있어 어느 한 바이트가 손상되면 보통 파일 전체가 오류가 됩니다.

SGPK는 header에 CRC32(앞 60바이트)를 기록하고, 섹션 테이블의 각 항목은 **해당 섹션 저장 바이트의 CRC32**를 기록하며, 압축 해제 후 원본 길이도 확인합니다. 손상이 특정 섹션으로 특정될 수 있어 도구가 불량 섹션만 보고하거나 건너뛸 수 있고, 파일 전체를 사용 불가로 취급하지 않습니다. 읽는 쪽은 비정상적으로 팽창한 압축 데이터도 거부해 압축 폭탄을 막습니다.


### 4. 임의 접근과 콘텐츠 마스크

`.mcstructure` / `.litematic`은 "NBT 트리 전체"입니다. 임의의 블록 하나를 읽으려면 파일 전체(및 gzip 스트림)를 끝까지 읽고 NBT 트리를 만들어야 합니다.

SGPK의 형식 설계는 구조/청크 단위 위치 지정을 허용합니다:

- manifest에 각 구조가 어떤 16³ 청크를 가지며 어느 pack에 속하고 pack 내 오프셋이 얼마인지 기록;
- 각 pack은 독립 압축되며, 구조가 여러 pack에 걸칠 수 있음;
- 읽기 마스크(`SGPK_CONTENT_BLOCKS` / `BLOCK_ENTITIES` / `ITEMS`)로 호출자가 블록만 로드하고 블록 엔티티나 컨테이너 아이템을 파싱하지 않게 할 수 있음;
- 디코딩은 구조 단위로 이루어지며 완전한 NBT 트리를 먼저 만들 필요가 없음.

현재 1.5의 `Archive` 읽기 쪽은 header, 섹션 테이블, manifest, 명시적으로 요청한 메타데이터만 읽고, pack은 청크에 접근할 때 읽고 검증하며 LRU 캐시에 넣습니다. `visitChunks`는 전체 그리드를 만들지 않고 16³ 청크 단위로 소비할 수 있으며, `decode`는 명시적으로 요청할 때만 구체화합니다. 플랫(mode 5) 레코드는 형식 수준의 예외로, 전체를 압축 해제한 뒤 슬라이싱해야 합니다.

### 5. 버전 에디션과 콘텐츠 계층화

베드락 형식은 베드락 블록만 표현할 수 있고 Java 형식은 Java 블록만 표현할 수 있습니다. 버전 간 변환은 보통 외부 도구가 먼저 NBT를 파싱하고 매핑 테이블에 따라 재구성해야 합니다.

SGPK는 버전 정보를 구조 수준 `edition` 섹션에 넣고 다음을 각각 저장합니다:

- 블록 palette + 그리드(두 버전 모두 "네임스페이스 ID + 상태"로 통일);
- 원시 블록 엔티티 NBT(type 7, edition에 따라 바이트 순서와 구조를 해석);
- 선택적 컨테이너 아이템 구조화 섹션(type 9: 슬롯 / 아이템 ID / 수량 / damage / 추가 NBT);
- 독립 액체 부가 레이어(type 6).

이 덕분에 Java ↔ 베드락 변환을 "같은 구조 모델 위에서" 할 수 있으며, 두 NBT 사이를 오가며 번역할 필요가 없습니다. SGPK 자체는 매핑 테이블을 유지하지 않으며 변환은 별도 프로젝트가 담당하지만, 형식은 변환에 필요한 정보를 이미 보존합니다.

### 6. 규모: "구조 블록"의 수준이 아님

`.mcstructure`는 구조 블록 저장 상한(일반적으로 64×256×64 수준)에 제약됩니다. 플러그인이 더 큰 범위의 저장을 허용하기도 하지만 비압축으로 인한 선형 증가는 마찬가지입니다. `.litematic`은 더 클 수 있지만 매 작업마다 파일 전체 압축 해제/NBT 파싱이 필요해 규모가 커지면 메모리와 파싱 시간이 병목이 됩니다.

SGPK의 단일 구조 셀 수는 64비트 카운트이며, 청크 레코드에 클리핑 크기가 있어 하나의 파일에 여러 구조를 담을 수 있습니다. 청크/희소/비트 패킹 등 모드는 "크고 비어 있는" 구조나 "반복이 많은" 구조가 셀당 32비트 정수로 퇴화하지 않게 합니다. 실제로 담을 수 있는 크기는 고정된 64×256×64가 아니라 메모리와 압축 후 크기에만 달려 있습니다.

### 7. 독립 규격, 안정적 C ABI, 언어 간 지원

`.mcstructure` / `.litematic`에는 서드파티 라이브러리를 위한 안정적인 읽기·쓰기 API가 없습니다. 모든 도구가 NBT 파싱과 형식 세부 사항을 직접 구현해야 하고, 버전이 바뀌면 각자 수정해야 합니다.

SGPK는 다음을 제공합니다:

- [형식 규격](docs/ko/format.md) (유일한 권위, 특정 모드의 소스에 의존하지 않음);
- 안정적 C ABI(`include/sgpk.h`) + C++ 라이브러리(`include/sgpk/`);
- Python / JS / Rust / Go 참조 구현;
- 모든 섹션과 모드에 명확한 호환 규칙이 있고, 새 내용은 선택적 섹션으로 배포되어 구버전 읽기 쪽이 무시할 수 있습니다.

이 프로젝트 밖의 플러그인/도구 입장에서 연동 비용은 "정적 라이브러리 하나 링크"이며, "NBT 구조 파싱을 다시 작성"하는 것이 아닙니다.

### 8. 확장성

SGPK의 1.x 규칙은 주 버전을 바꾸지 않고 선택적 섹션만 추가하는 것입니다. 읽기 쪽은 더 높은 minor를 수용하고 알 수 없는 섹션을 무시해야 합니다. 1.2의 `edition` / `items`가 이렇게 추가되었습니다. 구버전 읽기 쪽은 여전히 블록을 읽을 수 있고, 새 읽기 쪽은 새 내용을 필요할 때 사용할 수 있으며, 쓰기 쪽이 새 섹션을 쓰지 않으면 출력은 구버전 파일과 동등합니다.

`.mcstructure`의 필드는 베드락 버전이, `.litematic`은 Java의 구조 버전이 정하므로 서드파티가 기존 도구에 영향을 주지 않고 확장할 수 없습니다.

### 9. 실제 성능

SGPK가 모든 상황에서 우세한 것은 아닙니다:

- 목표가 "게임 내 구조 블록에 직접 로드"라면 `.mcstructure`가 네이티브 선택입니다;
- Java에서만 `.litematic`을 쓴다면 그것이 이미 준비된 선택입니다;
- SGPK는 이 두 생태계와 상호 운용하려면 변환기/도구가 필요합니다;
- 고엔트로피 데이터에서 SGPK의 압축률이 범용 gzip을 크게 앞서지 않습니다;
- 블록 엔티티 원시 NBT는 버전 간에 호환되지 않으므로 버전 간 변환에는 여전히 변환 계층이 필요합니다;
- 플랫(mode 5) 레코드는 부분 압축 해제가 불가능하고, 나머지 레코드는 청크 단위로 읽을 수 있으며, `Stream` 쓰기 쪽은 플랫 레코드를 생성하지 않습니다.

**SGPK가 적합한 경우**: 대형 프로젝션/구조 라이브러리, 단일 파일 다중 구조가 필요한 경우, 언어 간 도구 체인, Java↔베드락 변환 파이프라인, 섹션 수준 검증과 안정적 C ABI가 필요한 호스트(플러그인/서버/데스크톱 도구).

## 설계 요점

- **단일 파일 다중 팩**: 쓰기 쪽은 비압축 바이트 수 기준으로 자동 분할(기본 1 MiB)하며 팩마다 독립 CRC; manifest는 청크에 대응하는 팩과 오프셋을 기록하고 청크 레코드는 필요할 때 디코딩.
- **청크 분할 + 구조 수준 폴백**: 기본 16³ 청크 레코드(클리핑 크기 `dx,dy,dz` 포함, 균일 / 비트 패킹 / RLE / 컬럼 RLE / 희소 / 전역 팔레트 등 모드 지원); 구조가 작을 때는 "전체 비트 패킹"도 비교해 압축 후 크기가 작은 쪽을 선택.
- **규모**: 단일 구조 셀 수는 64비트 카운트 한도에만 제약되며 고정된 구조 부피 상한은 없음.
- **압축률은 데이터 의존적**: 반복/희소/박층 데이터는 보통 `.litematic`보다 좋고 고엔트로피 데이터는 최대 동등; 라이브러리는 절대적 보장을 하지 않음.
- **언어 간 일관성**: 형식 세부 사항은 규격에만 기록; `reference/` 아래 각 언어 구현과 C++ 쓰기 쪽은 서로 읽고 쓸 수 있으며 예제 파일은 `examples/` 참고.
- **1.2 선택적 확장**: 버전 에디션(Java / 베드락), 컨테이너 아이템 구조화 저장; 새 섹션을 쓰지 않으면 출력은 1.1과 동등하고 구버전 읽기 쪽은 새 섹션을 무시하며 블록을 읽을 수 있음.
- **콘텐츠 선택**: C ABI / C++는 읽기/쓰기 마스크 제공(블록만, 블록 엔티티 포함, 컨테이너 아이템 포함, 전체); 필요 없는 내용은 파싱/상주/기록하지 않음.

## 함께하기

- QQ 그룹 1139160562에 참여해 교류하거나 PR을 제출할 수 있습니다.

## 라이선스

MIT License, [LICENSE](LICENSE) 참고. 내장된 miniz(raw deflate / inflate / CRC32)는 public domain / Unlicense이며 [prebuilt/windows-x64/THIRD_PARTY_NOTICES.md](prebuilt/windows-x64/THIRD_PARTY_NOTICES.md) 참고.

이 프로젝트는 어떤 외부 프로젝트 코드도 포함하거나 링크하지 않으며, 라이브러리 자체는 표준 라이브러리와 miniz에만 의존합니다.
