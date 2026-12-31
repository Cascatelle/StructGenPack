# SGPK 1.5 接口与性能实施结果

> 日期：2026-12-31。环境：Windows x64，xmake 3.1.1，MSVC 工具链，Release。
> 基准程序：`tests/sgpk_bench.cpp`；回归程序：`tests/sgpk_selftest.cpp`、
> `tests/sgpk_c_abi_test.cpp`。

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
```

覆盖：新旧写端逐字节一致、惰性打开、按位内容、内存归档、Stream/Flat、区块写入器、
损坏段延迟报错、`Full` 立即报错、未提交写入器不破坏旧目标文件、C ABI v2。

## 基准结果（热文件缓存，单进程模式）

固定种子生成 8,847,360 格（320×96×288）地形与高熵结构；地形写端 `packTarget=64 KiB`。
每次运行独立进程，数值取对应模式输出。

| 场景 | 旧路径 | 新路径 |
|---|---:|---:|
| 地形写入 | 109.9 ms / 峰值 105.7 MB | 85.1 ms / 峰值 39.0 MB |
| 高熵 4.98 MB 文件打开 | 31.4 ms | 0.20 ms |
| 高熵 8M 格整网格解码 | 109.7 ms / 77.6 MB | 80.0 ms / 77.6 MB |
| 高熵 `visitChunks` | - | 45.5 ms / 43.8 MB |

地形写入两端文件均为 1770 B。高熵文件打开差距来自：旧 `open` 读取并解压全部 pack，
新 `open` 只读 manifest/调色板/液体等元数据。`visitChunks` 相比整网格解码减少约
33.8 MB 峰值内存。

## 已知验证边界

- 本仓库的独立构建、链接与回归已完成；未执行跨项目集成构建。
- 相对耗时门槛只适合同机版本对比，不属于接口正确性回归。
- 基准为单机热缓存结果，不代表所有磁盘、杀毒软件和并发负载下的绝对耗时。
