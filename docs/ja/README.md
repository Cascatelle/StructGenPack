# SGPK ドキュメント

[简体中文](../README.md) | [English](../en/README.md) | **日本語** | [한국어](../ko/README.md)

SGPK は Minecraft の投影と構造物のための単一ファイル保存形式で、このディレクトリはその仕様と API ドキュメントです。

## 読む順序

| やりたいこと | 最初に読むもの |
|---|---|
| ライブラリで `.sgpk` を読み書きするだけ | [ビルド](build.md) → [C ABI](api-c.md) または [C++ API](api-cpp.md) |
| Python / JS / Rust / Go を使う | [多言語バインディング](bindings.md) |
| パーサーを独自実装する / フォーマット検査する | [フォーマット仕様](format.md) |
| ファイル内の各セクションがどうなっているか見る | [フォーマット仕様](format.md) の「ファイルレイアウト」「セクション」の章 |
| `.mcstructure` / `.litematic` と比べて何が有利か | [README：なぜ SGPK か](../../README.ja.md) |

## ページ

- [ビルドとプリビルドライブラリ](build.md)：ソースからのビルド、プリビルドライブラリのリンク、実行時要件
- [フォーマット仕様](format.md)：header、セクションテーブル、manifest、パレット、チャンクレコード、全体レコード、追加レイヤーとブロックエンティティ
- [C ABI リファレンス](api-c.md)：`sgpk_open` / `sgpk_load` / `sgpk_writer_*` など全関数
- [C++ API](api-cpp.md)：`writeSgpk`、`Reader`、`StructureInput` などの型
- [多言語バインディング](bindings.md)：Python / JavaScript / Rust / Go リファレンス実装
- [1.5 実装とベンチマーク結果](design/api-performance-results.md)：回帰、性能データ、検証の境界

## サンプルファイル

`examples/sample.sgpk` は C++ 書き込み側が生成したもので、2 つの構造物（`small` とオフセット付きの `offset`）を含み、
パレットは 4 項目です。任意の言語のリファレンス実装で読めます：

```powershell
python -B reference/python/sgpk_reader.py examples/sample.sgpk
node reference/js/sgpk.mjs examples/sample.sgpk
```

## バージョン

- フォーマットバージョン：`1.2`（header の major/minor）
- ライブラリバージョン文字列：`SGPK 1.5.0`（`sgpk_version_string()`）

フォーマットのアップグレードは後方互換を保ちます：メジャーバージョンが異なるファイルは読み取りを拒否します；マイナーバージョンは増分拡張のみを行い、
読み取り側はより高い minor を受け入れ、知らないセクションを無視しなければなりません。1.2 で追加された edition/items はどちらもオプションのセクションです。
