# SGPK 文档

**简体中文** | [English](en/README.md) | [日本語](ja/README.md) | [한국어](ko/README.md)

SGPK 是面向 Minecraft 投影与结构的单文件存档格式，本目录是它的规范与 API 文档。

## 阅读路线

| 你想做的事 | 先读 |
|---|---|
| 只是用库读写 `.sgpk` | [构建](build.md) → [C ABI](api-c.md) 或 [C++ API](api-cpp.md) |
| 评审调用接口与性能方案 | [接口与性能优化设计](design/api-performance.md) |
| 用 Python / JS / Rust / Go | [多语言绑定](bindings.md) |
| 自己实现一个解析器 / 做格式检查 | [格式规范](format.md) |
| 看文件里各段长什么样 | [格式规范](format.md) 的「文件布局」「段」章节 |
| 与 `.mcstructure` / `.litematic` 比有什么优势 | [README：为什么用 SGPK](../README.md) |

## 页面

- [构建与预编译库](build.md)：从源码构建、链接预编译库、运行时要求
- [格式规范](format.md)：header、段表、manifest、调色板、区块记录、整条记录、附加层与方块实体
- [C ABI 参考](api-c.md)：`sgpk_open` / `sgpk_load` / `sgpk_writer_*` 等全部函数
- [C++ API](api-cpp.md)：`writeSgpk`、`Reader`、`StructureInput` 等类型
- [多语言绑定](bindings.md)：Python / JavaScript / Rust / Go 参考实现
- [接口与性能优化设计](design/api-performance.md)：新调用接口、惰性读取与流式写入方案
- [1.5 实施与基准结果](design/api-performance-results.md)：回归、性能数据与验证边界

## 示例文件

`examples/sample.sgpk` 由 C++ 写入端生成，包含两个结构（`small` 与带偏移的 `offset`），
调色板 4 项。可以用任意语言的参考实现读取：

```powershell
python -B reference/python/sgpk_reader.py examples/sample.sgpk
node reference/js/sgpk.mjs examples/sample.sgpk
```

## 版本

- 格式版本：`1.2`（header 里的 major/minor）
- 库版本字符串：`SGPK 1.5.0`（`sgpk_version_string()`）

格式升级保持向后兼容：主版本不同的文件拒绝读取；次版本只做增量扩展，
读取端必须接受更高 minor 并忽略不认识的段。1.2 新增的 edition/items 都是可选段。
