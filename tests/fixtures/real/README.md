# 真实样本夹具

这些 `.sgpk` 夹具由使用者提供的 5 个 `.litematic` 文件转换而来，用于读取、解码和真实规模回归。
原始 `.litematic` 文件不随仓库分发。

转换口径：

- 只转换方块层；不转换方块实体、实体、作者/描述等文件级元数据。
- 一个 `.litematic` region 写成一个独立 SGPK structure，不把多 region 合并成空体积很大的单结构。
- 方块状态统一保存为 String 值；SGPK 附加层为空。
- 源文件路径、大小、SHA-256 与转换结果如下。

| 夹具 | 原始文件 | 源字节 | SGPK 字节 | structures | cells | 非空气格 | 源 SHA-256 | SGPK SHA-256 |
|---|---|---:|---:|---:|---:|---:|---|---|
| `end-hall-sirius.sgpk` | `末地大厅-天狼星空间站.litematic` | 412883 | 179665 | 1 | 22106644 | 345391 | `4ef579fc…607e76a` | `a1b0f970…174ab5` |
| `shuxing-port.sgpk` | `「束星港」-+无刷沙机版.litematic` | 830305 | 434134 | 1 | 37922586 | 594433 | `ca96ccf8…2724b3f` | `82b429c3…74ae0bd77` |
| `grandcypher.sgpk` | `Grandcypher.litematic` | 552595 | 466749 | 59 | 5899188 | 346181 | `c9baf952…27476f1a` | `56cdae39…9f9c925` |
| `frost-crown.sgpk` | `霜冠王城-Java-1.20.1.litematic` | 88885 | 62353 | 1 | 2260992 | 496927 | `adf8e43e…0d0ff654b` | `14539c8c…baceb688ed` |
| `autosort-220.sgpk` | `220种全自动分类物品.litematic` | 38266 | 3874 | 1 | 56448 | 23016 | `b79d4214…4d4d9736` | `6956be2a…977ca5837` |

完整实测（体积、读取、写入）见
[1.5 实施与基准结果](../../../docs/design/api-performance-results.md)。
