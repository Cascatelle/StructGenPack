# SGPK 문서

[简体中文](../README.md) | [English](../en/README.md) | [日本語](../ja/README.md) | **한국어**

SGPK는 Minecraft 프로젝션과 구조물을 위한 단일 파일 저장 형식이며, 이 디렉터리는 그 규격과 API 문서입니다.

## 읽기 순서

| 하고 싶은 일 | 먼저 읽기 |
|---|---|
| 라이브러리로 `.sgpk` 읽고 쓰기만 하면 됨 | [빌드](build.md) → [C ABI](api-c.md) 또는 [C++ API](api-cpp.md) |
| Python / JS / Rust / Go 사용 | [다국어 바인딩](bindings.md) |
| 파서를 직접 구현 / 형식 검사 | [형식 규격](format.md) |
| 파일의 각 섹션이 어떻게 생겼는지 확인 | [형식 규격](format.md)의 "파일 레이아웃", "섹션" 장 |
| `.mcstructure` / `.litematic` 대비 장점 | [README: SGPK를 쓰는 이유](../../README.ko.md) |

## 페이지

- [빌드 및 사전 빌드 라이브러리](build.md): 소스에서 빌드, 사전 빌드 라이브러리 링크, 런타임 요구 사항
- [형식 규격](format.md): header, 섹션 테이블, manifest, 팔레트, 청크 레코드, 전체 레코드, 부가 레이어와 블록 엔티티
- [C ABI 레퍼런스](api-c.md): `sgpk_open` / `sgpk_load` / `sgpk_writer_*` 등 모든 함수
- [C++ API](api-cpp.md): `writeSgpk`, `Reader`, `StructureInput` 등의 타입
- [다국어 바인딩](bindings.md): Python / JavaScript / Rust / Go 참조 구현
- [1.5 구현 및 벤치마크 결과](design/api-performance-results.md): 회귀, 성능 데이터, 검증 경계

## 예제 파일

`examples/sample.sgpk`는 C++ 쓰기 쪽이 생성했으며, 두 구조(`small`과 오프셋이 있는 `offset`)를 포함하고 팔레트는 4항목입니다. 어떤 언어의 참조 구현으로도 읽을 수 있습니다:

```powershell
python -B reference/python/sgpk_reader.py examples/sample.sgpk
node reference/js/sgpk.mjs examples/sample.sgpk
```

## 버전

- 형식 버전: `1.2` (header의 major/minor)
- 라이브러리 버전 문자열: `SGPK 1.5.0` (`sgpk_version_string()`)

형식 업그레이드는 하위 호환을 유지합니다: 주 버전이 다른 파일은 읽기를 거부합니다. 부 버전은 증분 확장만 하며, 읽는 쪽은 더 높은 minor를 수용하고 알 수 없는 섹션을 무시해야 합니다. 1.2에서 추가된 edition/items는 모두 선택적 섹션입니다.
