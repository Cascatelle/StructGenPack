# SGPK 형식 규격 (1.2)

SGPK는 단일 파일, 임의 접근 가능한 프로젝션/구조 저장 형식입니다. 하나의 파일에 여러 구조를 담을 수 있고, 각 구조는 여러 "팩(pack)"으로 구성되며, 구조 내부는 16³ 청크 레코드로 인코딩되어 읽는 쪽이 필요한 부분만 디코딩할 수 있습니다.

이 규격이 유일한 권위입니다. 참조 구현은 `src/`, 각 언어 구현은 `reference/`를 참고하세요.

## 1. 기본 규약

- 모든 정수는 **리틀 엔디언**입니다.
- 부동소수점은 사용하지 않습니다. 좌표/크기는 부호 있는 32비트, 셀 수/카운트는 부호 없는 64비트 또는 varint입니다.
- `varint`: LEB128 부호 없는 가변 길이 정수(protobuf와 동일, 최대 10바이트).
- `shortstring`: `u16` 바이트 길이 + UTF-8 바이트.
- CRC32: zlib 다항식(IEEE), **압축된 저장 바이트**에 대해 계산.
- 압축: raw deflate(RFC 1951, zlib 헤더/트레일러 없음, windowBits = -15).
- 구조 선형 인덱스(`cell`): `x · sizeY · sizeZ + y · sizeZ + z`, `x`가 가장 느리고 `z`가 가장 빠름.
- 컬렉션 순서: manifest의 구조 순서가 구조 인덱스 순서.

## 2. 파일 레이아웃

```text
┌─────────────────────────────┐
│ 헤더 (64 B)                 │
├─────────────────────────────┤
│ 섹션 테이블 (40 B × N)      │
├─────────────────────────────┤
│ 섹션 데이터 (각각 deflate)  │
└─────────────────────────────┘
```

header의 64바이트:

| 오프셋 | 크기 | 필드 | 설명 |
|---:|---:|---|---|
| 0 | 4 | magic | `SGPK` |
| 4 | 2 | major | 현재 `1` |
| 6 | 2 | minor | 현재 `2` |
| 8 | 4 | headerSize | 고정 64 |
| 12 | 4 | flags | 예약, 0 |
| 16 | 8 | fileSize | 전체 파일 바이트 수 |
| 24 | 4 | sectionCount | 섹션 테이블 항목 수 |
| 28 | 4 | reserved | 0 |
| 32 | 8 | manifestOffset | manifest 섹션 데이터 오프셋(정보용) |
| 40 | 8 | manifestSize | manifest 섹션 원본 크기(정보용) |
| 48 | 4 | headerCrc | 앞 60바이트(이 필드를 0으로 둔 상태)의 CRC32 |
| 52 | 4 | reserved | 0 |
| 56 | 8 | reserved2 | 0 |

읽는 쪽은 magic, major, headerSize, fileSize == 실제 크기, headerCrc를 반드시 검증해야 하며, 나머지 필드는 무시할 수 있습니다.

## 3. 섹션 테이블

각 항목은 40바이트:

| 오프셋 | 크기 | 필드 |
|---:|---:|---|
| 0 | 4 | type |
| 4 | 4 | flags(0) |
| 8 | 8 | offset |
| 16 | 8 | storedSize(압축 후) |
| 24 | 8 | rawSize(압축 해제 후) |
| 32 | 4 | crc32(stored 바이트 대상) |
| 36 | 4 | reserved(0) |

섹션 타입:

| type | 이름 | 내용 |
|---:|---|---|
| 1 | manifest | 구조 디렉터리와 청크 인덱스 |
| 2 | palette | 각 구조의 팔레트 |
| 4 | pack | 청크 레코드/전체 레코드 바이트 스트림, 여러 섹션 가능 |
| 6 | liquid | 부가 레이어(물/용암), 선택 |
| 7 | blockEntity | 블록 엔티티 원시 NBT, 선택 |
| 8 | edition | 버전 에디션(Java/베드락)과 출처, 선택 |
| 9 | items | 컨테이너 아이템 구조화 목록, 선택 |

읽는 쪽은 섹션 테이블 순서대로 type 4 섹션을 모아 pack 0, 1, 2…로 취급합니다. manifest의 pack 인덱스가 이 순서입니다. liquid / blockEntity / edition / items 섹션이 없으면 해당 데이터는 비어 있는 것으로 간주합니다(Unknown / 아이템 없음).

## 4. manifest (type 1)

```text
u16 major           // 1
u16 minor           // 1
u16 structureCount
per structure:
    shortstring name
    i32 min[3]
    i32 size[3]
    u64 cells        // 비기본 셀 수
    u8  flags        // bit0 = 전체 레코드 모드
    u32 chunkCount   // 청크 모드의 청크 수; 전체 모드에서는 0
    if flags bit0 == 0:
        u8  bitmap[ceil(gx*gy*gz/8)]
        refs...
    else:
        varint packId
        varint offset
```

청크 그리드는 `min`/`size`로부터 도출됩니다(`floorDiv16` 내림):

```text
 cx0 = floor16(min.x)             cx1 = floor16(min.x + size.x - 1)
 gy/gz도 동일, gx = cx1 - cx0 + 1
```

**bitmap**의 `bit` 위치가 1이면 해당 청크가 존재하며, `bit` 순서:

```text
 bit = ((cy - cy0) * gz + (cz - cz0)) * gx + (cx - cx0)
```

바이트 내 LSB 우선(`bitmap[bit/8] & (1 << (bit%8))`).

**청크 참조**(bit이 작은 순서대로 하나씩 기록):

```text
varint packDelta
varint offsetField
```

읽는 쪽은 `previousPack` / `previousOffset`을 유지합니다(구조 시작 시 둘 다 0):

- `packDelta == 0`: `pack = previousPack`, `offset = previousOffset + offsetField`
- `packDelta != 0`: `pack = previousPack + packDelta`, `offset = offsetField` (팩 내 절대 오프셋)

**전체 레코드 모드**(flags bit0 = 1): `packId`는 절대 pack 인덱스, `offset`은 팩 내 절대 오프셋이며 mode 5 레코드를 가리킵니다.

manifest의 `chunkCount`는 bitmap에서 1인 비트 수와 같아야 합니다(전체 레코드 모드는 0).

## 5. palette (type 2)

구조 순서대로, 각 구조마다:

```text
u32 itemCount
per item:
    varint commonPrefixLen
    varint suffixLen
    u8 suffix[suffixLen]      // 이전 항목 직렬화 결과와의 공통 접두사 이후 바이트
```

항목 직렬화 내용(즉 suffix가 가리키는 전체 바이트):

```text
shortstring blockName
u16 stateCount
per state:
    shortstring key
    u8 type          // 1=Byte 3=Int 8=String (NBT 타입 번호 사용)
    shortstring value
```

0번 팔레트 항목은 기본 블록이어야 합니다(보통 `minecraft:air`). 그리드의 `-1`은 읽을 때 이것으로 매핑됩니다. 단일 구조 팔레트 항목 수 상한은 65535입니다.

## 6. 청크 레코드 (pack 내부)

각 레코드 헤더:

```text
u8 mode
u8 dx
u8 dy
u8 dz
```

`dx,dy,dz`는 해당 레코드가 구조와 교차하는 클리핑 크기(1..16)이며 `dx*dy*dz` 셀만 인코딩합니다. 셀 순서는 `(y*dz + z)*dx + x`입니다(y가 가장 느리고 x가 가장 빠름).

| mode | 이름 | 페이로드 |
|---:|---|---|
| 0 | 균일 | `u32 globalPaletteId` |
| 1 | 로컬 팔레트 비트 패킹 | `u16 count`, `varint globalId[count]`, `u8 width`, 비트 패킹 |
| 2 | 선형 RLE | `(varint run, varint localIndex)*` |
| 3 | 컬럼 RLE | `z`, `x` 순으로 순회, 각 열의 `(varint run, varint localIndex)`가 y를 덮음 |
| 4 | 팩 내 참조 | `varint offset`(이 팩 내에서 더 앞선 인라인 레코드 지시) |
| 6 | 희소 목록 | `u16 count`, `(varint cellIndex, varint globalId)*` |
| 7 | 전역 팔레트 비트 패킹 | `u8 width`, 비트 패킹 |

비트 패킹(mode 1/5/7)은 모두 LSB 우선입니다. 낮은 비트부터 `width`비트를 취하고 8비트가 차면 한 바이트를 씁니다.

mode 1의 `width = ceil(log2(count))`; mode 7의 `width = ceil(log2(팔레트 항목 수))`.

## 7. 전체 레코드 (mode 5)

구조 수준 폴백: 청크로 나누지 않고 전체 부피를 선형 순서로 비트 패킹합니다.

```text
u8 mode = 5
u8 width = ceil(log2(팔레트 항목 수))
비트 패킹 바이트        // 총 size.x*size.y*size.z개 값
```

값 0은 기본 블록을 나타내며, 나머지는 전역 팔레트 인덱스입니다.

## 8. pack과 청크 분할

- 각 pack은 연속 바이트 섹션이며, 내부에 manifest의 bit 순서대로 청크 레코드가 차례로 배치됩니다.
- 쓰기 쪽은 비압축 누적 바이트가 `packTarget`(기본 1 MiB)에 도달하면 새 pack으로 분할; 분할 시점은 읽는 쪽에 영향을 주지 않음.
- 같은 구조가 여러 pack에 걸칠 수 있고, 다른 구조가 하나의 pack을 공유할 수도 있음.
- mode 4 참조는 **같은 pack 내에서 더 앞선** 레코드만 가리킬 수 있음.

## 9. 부가 레이어(type 6)와 블록 엔티티(type 7)

두 섹션 모두 구조 순서대로 기록되며, 데이터가 없는 구조는 카운트 0을 씁니다.

부가 레이어:

```text
u32 count
per entry:
    varint cell
    varint paletteId
```

블록 엔티티:

```text
u32 count
per entry:
    varint cell
    varint nbtLen
    u8 nbt[nbtLen]
```

`cell`이 범위를 벗어나거나 `paletteId`가 팔레트를 넘으면 파일이 손상된 것으로 간주합니다.

## 10. 버전 에디션 (type 8)

선택적 섹션, 구조 순서대로 각 구조마다:

```text
u8  edition          // 0=unknown, 1=java, 2=bedrock
u8  flags            // bit0=editionVersion 포함; bit1=sourcePack 포함
if flags & 1:
    u32 editionVersion
if flags & 2:
    shortstring sourcePack
```

- 섹션이 없으면 모든 구조 `edition=unknown`.
- `editionVersion`: Java는 `MinecraftDataVersion`(예: 4790), 베드락은 블록 팔레트 `version`(예: 18168865)을 기록. 매핑 테이블 선택과 아이템 부가 데이터 해석에 사용.
- `sourcePack`: addon/mod 패키지 이름, 출처 표시용일 뿐 대상 쪽에 같은 이름의 패키지가 설치되어 있을 것을 요구하지 않음.
- 이 섹션은 palette 의미를 바꾸지 않음; 읽는 쪽은 edition에 따라 블록 ID/상태와 블록 엔티티 NBT를 해석.

## 11. 컨테이너 아이템 (type 9)

선택적 섹션, 구조 순서대로 컨테이너 블록 안의 아이템만 기록:

```text
per structure:
    u32 containerCount
    per container:
        varint cell          // 구조 선형 인덱스
        u32    itemCount
        per item:
            varint slot      // 0xFFFF = 슬롯 없음
            shortstring itemId
            u16 count
            u16 damage       // 0xFFFF = 알 수 없음/해당 없음
            varint dataLen
            u8 data[dataLen] // edition 네이티브 아이템 부가 NBT
```

- `data`의 바이트 형식은 `edition + editionVersion`이 결정합니다(Java 빅 엔디언 NBT, 베드락 리틀 엔디언 NBT).
- 이 섹션은 블록 엔티티 섹션(type 7)과 병행하는 구조화 뷰이며, BE 원시 NBT와 바이트 단위로 일치할 것을 요구하지 않습니다.
- 읽는 쪽은 items 섹션을 우선 사용; 없으면 BE NBT를 직접 파싱할 수 있지만 형식 라이브러리는 범용 NBT 해석기를 제공하지 않습니다.
- `cell`이 범위를 벗어나면 파일이 손상된 것으로 간주합니다.

## 12. 쓰기 쪽 전략 (비강제)

규격은 바이트 형식만 제약하며 인코딩 선택을 강제하지 않습니다. 현재 C++/참조 구현의 선택:

- 구조 부피 ≤ 200만 셀이고 팔레트 ≤ 1024항목이면 "청크"와 "전체"를 모두 계산해 deflate 후 크기가 작은 쪽 선택; 부피가 더 크면 전체 원본 크기로 프록시 추정을 해 확실히 질 후보에는 압축 비용을 치르지 않음.
- 팔레트 > 1024항목이면 전체 비교를 하지 않음(셀 비트 폭이 너무 큼).
- 청크 내 비트 패킹은 항상 생성; RLE/컬럼 RLE/희소/전역 비트 패킹은 휴리스틱으로 시도해 가장 작은 것 선택.
- 팩 내 완전히 동일한 레코드는 mode 4 참조로 중복 제거.

읽는 쪽은 위 선택에 의존하지 말고 레코드 헤더에 따라 해석해야 합니다.

## 13. 규모와 제한

| 항목 | 제한 |
|---|---|
| 단일 파일 구조 수 | `u16` (manifest) |
| 단일 구조 부피 | 64비트 카운트 한도; 실제로는 메모리 제약 |
| 단일 구조 팔레트 | 65535항목 |
| 청크 크기 | 1..16 (구조 경계에 따라 클리핑) |
| 비트 패킹 width | 1..16 |
| 압축 폭탄 방어 | 섹션 rawSize와 압축 해제 결과 비교 |

## 14. 버전 역사

- **1.0**: header/섹션 테이블/manifest/팔레트/균일-비트 패킹-RLE-컬럼 RLE/팩 내 참조/다중 팩.
- **1.1**: 청크 레코드에 클리핑 크기 `dx,dy,dz` 추가; 구조 수준 전체 모드(mode 5); 희소(6)와 전역 비트 패킹(7); 부가 레이어 섹션(6)과 블록 엔티티 섹션(7).
- **1.2**: 선택적 섹션 `edition`(8, 버전 에디션)과 `items`(9, 컨테이너 아이템) 추가; 기존 header/manifest/palette/pack/청크 레코드 형식은 변경 없음.

호환 규칙:

- 주 버전은 **파괴적 변경** 시에만 증가; 읽는 쪽은 다른 주 버전만 거부.
- 부 버전은 증분 확장만 수행: 선택적 섹션이나 새 모드 추가. 읽는 쪽은 **더 높은 minor를 반드시 수용**하고 알 수 없는 섹션 타입을 무시해야 하며, minor가 더 높다는 이유로 파일을 거부해서는 안 됨.
- manifest, palette, pack과 기존 청크 모드의 바이트 형식은 안정적으로 유지; 새 기능은 버전 번호로 기능 스위치를 두지 않고 섹션의 존재 여부로 활성화.
