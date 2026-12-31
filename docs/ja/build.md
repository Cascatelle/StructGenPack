# ビルドとプリビルドライブラリ

SGPK は独立した C++20 静的ライブラリです：ゲームサーバー、プラグイン、外部の構造物ツールに依存しません。
唯一の第三者依存は miniz（raw deflate / inflate / CRC32、public domain）です。

## ソースからビルド

```powershell
cd StructGenPack
XMAKE_STATS=false xmake -y
```

生成物：

```text
build/windows/x64/release/sgpk.lib
```

xmake はパッケージ管理を通じて miniz を取得します；静的ライブラリをリンクする際は miniz も同時にリンクする必要があります（プリビルドパッケージでは統合済み、後述）。

### 手動コンパイル（任意のコンパイラ）

```powershell
clang++ -std=c++20 -O2 -Iinclude -c src/*.cpp
# さらに miniz と前の手順の .o をリンクする
```

または `src/*.cpp` と `include/` を CMake/xmake プロジェクトにまとめて追加します。要件：

- C++20
- リトルエンディアンのプラットフォーム（Windows x64 / Linux x64 / macOS ARM64 などはすべて満たす）
- 呼び出し側と一致する C++ ランタイム（MSVC コンパイラでは `/MD` に統一）

## プリビルドライブラリ

`prebuilt/windows-x64/` は v1.5.0 の Windows x64 静的ライブラリを提供します：

```text
prebuilt/windows-x64/
├── include/sgpk.h + include/sgpk/*.h
├── lib/sgpk.lib             # miniz 統合済み、自己完結
├── LICENSE / VERSION / SHA256SUMS
└── README.md                # リンク例と注意事項
```

- コンパイラ：MSVC / clang-cl（同一の MSVC ABI）；ランタイム：**/MD**
- ライブラリには `std::vector` / `std::string` などの C++ オブジェクトが含まれるため、呼び出し側は同じ CRT（/MD）を使わなければなりません；
  /MT や別のランタイムを混用すると問題が発生します
- C プログラムもリンクできます（オブジェクトに `/DEFAULTLIB` 指令が含まれる）。C++ リンカーまたは
  `clang-cl /MD app.c sgpk.lib` を推奨します

CMake：

```cmake
add_library(sgpk STATIC IMPORTED)
set_target_properties(sgpk PROPERTIES
    IMPORTED_LOCATION "${SGPK_DIR}/lib/sgpk.lib"
    INTERFACE_INCLUDE_DIRECTORIES "${SGPK_DIR}/include")
target_link_libraries(app PRIVATE sgpk)
```

## プラットフォームと生成物

| プラットフォーム | 生成物 | 状態 |
|---|---|---|
| Windows x64（MSVC ABI） | `sgpk.lib` | プリビルドパッケージを公開済み |
| Linux / macOS | `libsgpk.a` | ソースからビルド、プリビルドパッケージ未公開 |

プラットフォーム間で形式の差異はありません：`.sgpk` ファイルは CPU アーキテクチャやバイト順に依存しないよう
すべてのフィールドがリトルエンディアンで定義されているため、任意のプラットフォームで書き出したファイルを他のプラットフォームで読み取れます。

## バージョン

- フォーマットバージョン：1.2（`sgpk_format_major/minor`）
- ライブラリバージョン文字列：`SGPK 1.5.0`
- プリビルドパッケージのバージョン：`prebuilt/windows-x64/VERSION` を参照

## プリビルドパッケージの検証

```text
sha256sum -c prebuilt/windows-x64/SHA256SUMS
```

## ライセンス

MIT、リポジトリルートの [LICENSE](../../LICENSE) を参照；miniz は public domain / Unlicense です。
