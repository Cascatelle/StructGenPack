# SGPK 1.5 接口与性能实施结果

> 日期：2026-12-31。环境：Windows x64，xmake 3.1.1，MSVC 工具链，Release。
> 回归程序：`tests/sgpk_selftest.cpp`、`tests/sgpk_c_abi_test.cpp`、
> `tests/sgpk_fixtures_test.cpp`。真实样本：`tests/fixtures/real/`。

## 完成内容

- C++ `Archive`：按段读取、按 pack 解压、有界 LRU 缓存、`visitChunks` 逐 16³ 区块消费、
  `decode` 显式物化、错误 `Result`、借用/接管内存打开。
- C++ `ArchiveWriter`：借用视图输入、临时文件原子替换、`Stream/Smallest/Flat`、
  `StructureSink` 逐区块写入、临时段按需创建。
- C ABI v2：`sgpk_archive_*` 与 `sgpk_archive_writer_*`，版本化请求、错误出参、
  连续视图和区块回调。
- 旧 C/C++ 接口保留：`Reader`、`writeSgpk` 转调新实现；旧 C ABI 符号不变。
- 格式仍为 1.2，没有修改 `.sgpk` 字节布局；`Size + Smallest` 与旧写端逐字节一致。

## 回归结果

```text
sgpk_selftest.exe:   41 项检查，失败 0 项
sgpk_cabi_test.exe:  28 项检查，失败 0 项
sgpk_fixtures_test.exe: 25 项检查，失败 0 项
```

覆盖：新旧写端逐字节一致、惰性打开、按位内容、内存归档、Stream/Flat、区块写入器、
损坏段延迟报错、`Full` 立即报错、未提交写入器不破坏旧目标文件、C ABI v2。

## 真实样本对比（`.litematic` / `.sgpk` / `.mcstructure`）

5 个真实 `.litematic` 样本，共 68,245,858 格、1,805,948 个非空气方块。同机 Windows x64
Release、热文件缓存、每个指标重复 3 次取平均。只转换方块层，不包含方块实体、实体、物品
和文件描述；一个 `.litematic` region 写成一个 SGPK structure。`.mcstructure` 只能存
单结构，因此多 region 样本会写成每个 region 一个文件。

体积（bytes）：

| 样本 | 格数 | 源 `.litematic` | 重编码 `.litematic`（仅方块） | `.sgpk` | `.mcstructure` |
|---|---:|---:|---:|---:|---:|
| 末地大厅-天狼星空间站 | 22106644 | 412883 | 405243 | 179665 | 88504276 |
| 「束星港」-+无刷沙机版 | 37922586 | 830305 | 805525 | 434134 | 151775377 |
| Grandcypher | 5899188 | 552595 | 562871 | 466749 | 24621440 |
| 霜冠王城-Java-1.20.1 | 2260992 | 88885 | 87160 | 62353 | 9050696 |
| 220种全自动分类物品 | 56448 | 38266 | 4379 | 3874 | 239552 |

读取（ms，解析/打开 + 解码/遍历）：

| 样本 | `.litematic` | `.sgpk` | `.mcstructure` |
|---|---:|---:|---:|
| 末地大厅-天狼星空间站 | 185.5 | 42.1 | N/A |
| 「束星港」-+无刷沙机版 | 328.3 | 70.2 | N/A |
| Grandcypher | 97.1 | 19.5 | 2654.3 |
| 霜冠王城-Java-1.20.1 | 16.7 | 6.2 | 1315.9 |
| 220种全自动分类物品 | 33.1 | 0.41 | 32.4 |

写入（ms，包含输出文件写入；多 region 样本为逐 region 总和）：

| 样本 | `.litematic` | `.sgpk` | `.mcstructure` |
|---|---:|---:|---:|
| 末地大厅-天狼星空间站 | 525.6 | 172.5 | 13543.8 |
| 「束星港」-+无刷沙机版 | 923.6 | 319.8 | 24280.1 |
| Grandcypher | 273.2 | 212.1 | 3246.9 |
| 霜冠王城-Java-1.20.1 | 70.7 | 43.2 | 1395.2 |
| 220种全自动分类物品 | 3.04 | 6.39 | 35.8 |

两个超过 1,600 万格的样本在当前参考 `.mcstructure` 读取器上触发了 NBT 列表元素上限，
因此读取时间记为 N/A；它们的 `.mcstructure` 文件已成功写出并计入体积/写入表。原始
`.litematic` 是用户文件实态，可能带方块层以外的数据；重编码 `.litematic` 与 `.sgpk`
两列用于同方块层口径对比。
多 region 样本的 `.litematic` 重建/写入为逐 region 文件之和，`.sgpk` 保持单文件多结构。

夹具与 SHA-256 见 [tests/fixtures/real/README.md](../../tests/fixtures/real/README.md)。

## 已知验证边界

- 本仓库的独立构建、链接与回归已完成；未执行跨项目集成构建。
- 真实样本对比只覆盖方块层；方块实体、实体、物品与文件级元数据不在转换范围内。
- 基准为单机热缓存结果，不代表所有磁盘、杀毒软件和并发负载下的绝对耗时。
