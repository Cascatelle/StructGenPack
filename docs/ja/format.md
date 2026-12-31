# SGPK フォーマット仕様（1.2）

SGPK は単一ファイルでランダムアクセス可能な投影/構造物の保存形式です：1 つのファイルに複数の構造物を格納でき、
各構造物は複数の「パック（pack）」から成り、構造物内部は 16³ のチャンクレコードでエンコードされ、読み取り側は必要な部分だけをデコードできます。

本仕様が唯一の権威です。リファレンス実装は `src/`、各言語の実装は `reference/` を参照してください。

## 1. 基本規約

- すべての整数は**リトルエンディアン**です。
- 浮動小数点は使用しません；座標/サイズは符号付き 32 ビット、セル数/個数は符号なし 64 ビットまたは varint です。
- `varint`：LEB128 符号なし可変長整数（protobuf と同じ、最大 10 バイト）。
- `shortstring`：`u16` のバイト長 + UTF-8 のバイト列。
- CRC32：zlib の多項式（IEEE）、**圧縮後の格納バイト列**に対して計算。
- 圧縮：raw deflate（RFC 1951、zlib ヘッダー/トレーラーなし、windowBits = -15）。
- 構造物の線形添字（`cell`）：`x · sizeY · sizeZ + y · sizeZ + z`、`x` が最も遅く、`z` が最も速い。
- 集合の順序：manifest 内の構造物の順序が構造物添字の順序です。

## 2. ファイルレイアウト

```text
┌─────────────────────────────┐
│ header（64 B）               │
├─────────────────────────────┤
│ section table（40 B × N）    │
├─────────────────────────────┤
│ section データ（各 deflate） │
└─────────────────────────────┘
```

header の 64 バイト：

| オフセット | サイズ | フィールド | 説明 |
|---:|---:|---|---|
| 0 | 4 | magic | `SGPK` |
| 4 | 2 | major | 現在 `1` |
| 6 | 2 | minor | 現在 `2` |
| 8 | 4 | headerSize | 固定 64 |
| 12 | 4 | flags | 予約、0 |
| 16 | 8 | fileSize | ファイル全体のバイト数 |
| 24 | 4 | sectionCount | セクションテーブルの項目数 |
| 28 | 4 | reserved | 0 |
| 32 | 8 | manifestOffset | manifest セクションデータのオフセット（情報用） |
| 40 | 8 | manifestSize | manifest セクションの元のサイズ（情報用） |
| 48 | 4 | headerCrc | 先頭 60 バイト（このフィールドを 0 にしたもの）の CRC32 |
| 52 | 4 | reserved | 0 |
| 56 | 8 | reserved2 | 0 |

読み取り側は magic、major、headerSize、fileSize == 実際のサイズ、headerCrc を検証しなければなりません；
その他のフィールドは無視できます。

## 3. セクションテーブル

各項目 40 バイト：

| オフセット | サイズ | フィールド |
|---:|---:|---|
| 0 | 4 | type |
| 4 | 4 | flags（0） |
| 8 | 8 | offset |
| 16 | 8 | storedSize（圧縮後） |
| 24 | 8 | rawSize（展開後） |
| 32 | 4 | crc32（stored バイト列に対して） |
| 36 | 4 | reserved（0） |

セクションタイプ：

| type | 名前 | 内容 |
|---:|---|---|
| 1 | manifest | 構造物ディレクトリとチャンク索引 |
| 2 | palette | 各構造物のパレット |
| 4 | pack | チャンクレコード/全体レコードのバイトストリーム、複数セクション可 |
| 6 | liquid | 追加レイヤー（水/溶岩）、オプション |
| 7 | blockEntity | ブロックエンティティの生 NBT、オプション |
| 8 | edition | バージョンダイアレクト（Java/Bedrock）と出所、オプション |
| 9 | items | コンテナ物品の構造化リスト、オプション |

読み取り側はセクションテーブルの順序で type 4 セクションを集め、pack 0、1、2… とします；
manifest の pack 添字はこの順序です。
liquid / blockEntity / edition / items セクションがない場合は、対応するデータが空（Unknown / 物品なし）とみなします。

## 4. manifest（type 1）

```text
u16 major           // 1
u16 minor           // 1
u16 structureCount
per structure:
    shortstring name
    i32 min[3]
    i32 size[3]
    u64 cells        // 既定以外のセル数
    u8  flags        // bit0 = 全体レコードモード
    u32 chunkCount   // チャンクモードでのチャンク数；全体レコードモードでは 0 を書く
    if flags bit0 == 0:
        u8  bitmap[ceil(gx*gy*gz/8)]
        refs...
    else:
        varint packId
        varint offset
```

チャンクグリッドは `min`/`size` から導出されます（`floorDiv16` は切り捨て）：

```text
 cx0 = floor16(min.x)             cx1 = floor16(min.x + size.x - 1)
 gy/gz も同様、gx = cx1 - cx0 + 1
```

**bitmap** の `bit` 位置が 1 ならそのチャンクが存在します；`bit` の順序：

```text
 bit = ((cy - cy0) * gz + (cz - cz0)) * gx + (cx - cx0)
```

バイト内は LSB 優先（`bitmap[bit/8] & (1 << (bit%8))`）。

**チャンク参照**（bit が小さい順に 1 つずつ書く）：

```text
varint packDelta
varint offsetField
```

読み取り側は `previousPack` / `previousOffset` を保持します（構造物の開始時はどちらも 0）：

- `packDelta == 0`：`pack = previousPack`、`offset = previousOffset + offsetField`
- `packDelta != 0`：`pack = previousPack + packDelta`、`offset = offsetField`（パック内の絶対オフセット）

**全体レコードモード**（flags bit0 = 1）：`packId` は絶対 pack 添字、`offset` はパック内の絶対オフセットで、
mode 5 レコードを指します。

manifest の `chunkCount` は bitmap で 1 になっている数と等しくなければなりません（全体レコードモードでは 0）。

## 5. palette（type 2）

構造物の順序で、各構造物：

```text
u32 itemCount
per item:
    varint commonPrefixLen
    varint suffixLen
    u8 suffix[suffixLen]      // 前の項目のシリアライズ結果との共通接頭辞より後ろのバイト列
```

項目のシリアライズ内容（すなわち suffix が指す完全なバイト列）：

```text
shortstring blockName
u16 stateCount
per state:
    shortstring key
    u8 type          // 1=Byte 3=Int 8=String（NBT の型番号に準拠）
    shortstring value
```

0 番のパレット項目は既定ブロック（通常は `minecraft:air`）でなければならず、グリッドの `-1` は読み戻すとこれにマップされます。
単一構造物のパレット項目数の上限は 65535 です。

## 6. チャンクレコード（pack 内）

各レコードのヘッダー：

```text
u8 mode
u8 dx
u8 dy
u8 dz
```

`dx,dy,dz` はそのレコードと構造物が交差するトリミングサイズ（1..16）で、`dx*dy*dz` セルのみをエンコードします；
セル内の順序は `(y*dz + z)*dx + x`（y が最も遅く、x が最も速い）。

| mode | 名前 | ペイロード |
|---:|---|---|
| 0 | 均一 | `u32 globalPaletteId` |
| 1 | 局所パレットのビットパッキング | `u16 count`, `varint globalId[count]`, `u8 width`, ビットパッキング |
| 2 | 線形 RLE | `(varint run, varint localIndex)*` |
| 3 | 列指向 RLE | `z`、`x` の順に走査し、各列 `(varint run, varint localIndex)` が y を覆う |
| 4 | パック内参照 | `varint offset`（このパック内のより前のインラインレコードを指す） |
| 6 | スパースリスト | `u16 count`, `(varint cellIndex, varint globalId)*` |
| 7 | グローバルパレットのビットパッキング | `u8 width`, ビットパッキング |

ビットパッキング（mode 1/5/7）はすべて LSB 優先です：下位ビットから `width` ビット取り、8 ビットたまったら 1 バイトを書きます。

mode 1 の `width = ceil(log2(count))`；mode 7 の `width = ceil(log2(パレット項目数))`。

## 7. 全体レコード（mode 5）

構造物レベルのフォールバック：チャンクに分けず、体積全体を線形順序でビットパッキングします。

```text
u8 mode = 5
u8 width = ceil(log2(パレット項目数))
ビットパッキング bytes        // 合計 size.x*size.y*size.z 個の値
```

値 0 は既定ブロックを表し、その他はグローバルパレットの添字です。

## 8. pack とチャンク化

- 各 pack は連続したバイト列で、内部には manifest の bit 順にチャンクレコードが並びます。
- 書き込み側は非圧縮の累計バイト数が `packTarget`（既定 1 MiB）に達すると新しいパックに切ります；切り替えのタイミングは読み取り側に影響しません。
- 同じ構造物は複数の pack にまたがれます；異なる構造物が 1 つの pack を共有することもできます。
- mode 4 の参照は**同じ pack 内のより前**のレコードのみを指せます。

## 9. 追加レイヤー（type 6）とブロックエンティティ（type 7）

両方のセクションとも構造物の順序で並びます；データのない構造物は個数 0 を書きます。

追加レイヤー：

```text
u32 count
per entry:
    varint cell
    varint paletteId
```

ブロックエンティティ：

```text
u32 count
per entry:
    varint cell
    varint nbtLen
    u8 nbt[nbtLen]
```

`cell` が範囲外、または `paletteId` がパレットを超える場合はファイル破損とみなします。

## 10. バージョンダイアレクト（type 8）

オプションのセクションで、構造物の順序で、各構造物：

```text
u8  edition          // 0=unknown, 1=java, 2=bedrock
u8  flags            // bit0=editionVersion あり；bit1=sourcePack あり
if flags & 1:
    u32 editionVersion
if flags & 2:
    shortstring sourcePack
```

- セクションがない場合 = すべての構造物が `edition=unknown`。
- `editionVersion`：Java は `MinecraftDataVersion`（例 4790）を書き、Bedrock はブロックパレットの `version`
  （例 18168865）を書きます。マッピングテーブルの選択と物品追加データの解釈に使います。
- `sourcePack`：addon/mod のパック名で、出所の印にすぎず、対象側に同名パックのインストールを要求しません。
- このセクションは palette の意味を変えません；読み取り側は edition に従ってブロック ID/状態とブロックエンティティ NBT を解釈します。

## 11. コンテナ物品（type 9）

オプションのセクションで、構造物の順序で、コンテナブロック内の物品のみを記録します：

```text
per structure:
    u32 containerCount
    per container:
        varint cell          // 構造物の線形添字
        u32    itemCount
        per item:
            varint slot      // 0xFFFF = スロットなし
            shortstring itemId
            u16 count
            u16 damage       // 0xFFFF = 不明/該当なし
            varint dataLen
            u8 data[dataLen] // edition ネイティブの物品追加 NBT
```

- `data` のバイト形式は `edition + editionVersion` が決めます（Java はビッグエンディアン NBT、Bedrock はリトルエンディアン NBT）。
- このセクションはブロックエンティティセクション（type 7）と並行する構造化ビューで、BE の生 NBT とバイト単位で一致することを要求しません。
- 読み取り側は items セクションを優先して使います；欠けている場合は BE NBT を独自に解析できますが、フォーマットライブラリは汎用 NBT インタープリターを提供しません。
- `cell` が範囲外の場合はファイル破損とみなします。

## 12. 書き込み側の戦略（強制ではない）

仕様はバイト形式のみを規定し、エンコードの選択を強制しません。現在の C++ / リファレンス実装の選択：

- 構造物体積 ≤ 200 万セルかつパレット ≤ 1024 項目のときは「チャンク化」と「全体」の両方を計算し、deflate 後のサイズが小さい方を選びます；
  体積がより大きいときは全体の元サイズで代理推定し、勝ち目のない候補に圧縮コストを払わないようにします。
- パレット > 1024 項目のときは全体比較を行いません（1 セルのビット幅が大きすぎるため）。
- チャンク内のビットパッキングは常に生成します；RLE/列指向 RLE/スパース/グローバルビットパッキングをヒューリスティックで試し、最小のものを取ります。
- パック内で完全に同一のレコードは mode 4 の参照で重複除去します。

読み取り側は上記の選択に依存してはならず、レコードヘッダーに従って解釈するだけです。

## 13. 規模と制限

| 項目 | 制限 |
|---|---|
| 単一ファイルの構造物数 | `u16`（manifest） |
| 単一構造物の体積 | 64 ビットカウントによる制限；実際はメモリに制約される |
| 単一構造物のパレット | 65535 項目 |
| チャンクサイズ | 1..16（構造物の境界でトリミング） |
| ビットパッキング width | 1..16 |
| 圧縮ボム対策 | セクションの rawSize と展開結果を照合 |

## 14. バージョン履歴

- **1.0**：header/セクションテーブル/manifest/パレット/均一-ビットパッキング-RLE-列指向 RLE/パック内参照/複数パック。
- **1.1**：チャンクレコードにトリミングサイズ `dx,dy,dz`；構造物レベルの全体モード（mode 5）；スパース（6）とグローバルビットパッキング（7）；
  追加レイヤーセクション（6）とブロックエンティティセクション（7）。
- **1.2**：オプションのセクション `edition`（8、バージョンダイアレクト）と `items`（9、コンテナ物品）を追加；
  既存の header/manifest/palette/pack/チャンクレコード形式は不変。

互換規則：

- メジャーバージョンは**破壊的変更**のときのみ増えます；読み取り側は異なるメジャーバージョンだけを拒否します。
- マイナーバージョンは増分拡張のみ：オプションのセクションまたは新しいモードを追加します。読み取り側は**より高い minor を受け入れなければならず**、
  知らないセクションタイプを無視します；minor が高いという理由でファイルを拒否してはなりません。
- manifest、palette、pack、既存のチャンクモードのバイト形式は安定を保ちます；新機能はセクションの有無によって有効になり、
  バージョン番号で機能を切り替えるのではありません。
