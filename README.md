# StructGenPack（SGPK）

**简体中文** | [English](README.en.md) | [日本語](README.ja.md) | [한국어](README.ko.md)

SGPK 是一种面向 **Minecraft 投影与结构** 的单文件存档格式：单文件多结构、分段压缩、
单结构体积只受 64 位计数与内存限制；同时提供一个不依赖 Minecraft 服务端的 C++ 静态库
与稳定 C ABI，让 C / C++ / Python / JavaScript / Rust / Go 都能读写同一种 `.sgpk` 文件。

本项目是 **独立库**：不依赖任何游戏服务端、插件或外部结构工具，采用 **MIT License**，
格式规范与实现都是本项目自己的。

## 示例

写入一个 `.sgpk`（C ABI，完整示例见 [C ABI 参考](docs/api-c.md)）：

```c
sgpk_structure_input input = {0};
input.name = "demo";
input.size[0] = 2; input.size[1] = 1; input.size[2] = 2;
input.palette_count = 2;
input.palette = palette;   /* palette[0] 必须是默认方块（空气） */
input.grid = grid;         /* x·sizeY·sizeZ + y·sizeZ + z，-1 = 默认 */

const char* error = NULL;
sgpk_writer* writer = sgpk_writer_create("demo.sgpk", &error);
sgpk_writer_add(writer, &input, &error);
sgpk_writer_finish(writer, &error);
sgpk_writer_destroy(writer);
```

读取（一次拿整个结构；也可以分步随机访问）：

```c
sgpk_structure_data data;
if (sgpk_load("demo.sgpk", 0, &data, &error) == 0) {
    /* data.info / data.palette / data.grid / data.liquids / data.block_entities */
    sgpk_free_structure(&data);
}
```

## 组成

| 部分 | 内容 |
|---|---|
| 格式规范 | [docs/format.md](docs/format.md)：文件布局、manifest、调色板、区块记录、包与段 |
| C++ 库 | `include/sgpk/` + `src/`（C++20，仅依赖标准库与 miniz） |
| C ABI | `include/sgpk.h`：读取、写入、一次性读取、内容掩码、edition/items、附加层/方块实体 |
| 多语言 | `reference/`：Python / JavaScript / Rust / Go 的参考读写实现 |
| 预编译库 | `prebuilt/windows-x64/`：自包含 `sgpk.lib` + 头文件 + 校验和 |

## 从这里开始

- [构建与预编译库](docs/build.md)：xmake 构建、CMake/MSVC 链接、预编译包用法
- [格式规范](docs/format.md)：想自己实现解析器或检查文件时读这个
- [C ABI 参考](docs/api-c.md)：所有函数、所有权规则与错误处理
- [C++ API](docs/api-cpp.md)：`writeSgpk` / `Reader` / 数据结构
- [多语言绑定](docs/bindings.md)：Python / JS / Rust / Go 的读写示例

## 本站内容

- **指南**：[构建](docs/build.md) · [多语言绑定](docs/bindings.md)
- **参考**：[格式规范](docs/format.md) · [C ABI](docs/api-c.md) · [C++ API](docs/api-cpp.md)
- **示例**：[examples/sample.sgpk](examples/sample.sgpk)（两个结构，含偏移结构）
- **文档索引**：[docs/README.md](docs/README.md)

## 真实格式对比（`.litematic` / `.sgpk` / `.mcstructure`）

5 个真实 `.litematic` 样本，共 68,245,858 格、1,805,948 个非空气方块。只转换方块层，
一个 `.litematic` region 写成一个 SGPK structure；`.mcstructure` 只能单结构，因此多 region
样本按 region 拆成多个文件。同机 Windows x64 Release、热文件缓存，每个指标重复 3 次。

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

两个超过 1,600 万格的样本在当前 `.mcstructure` 读取器上触发 NBT 列表上限，读取记为 N/A，
但文件写出和体积已正常统计。原始 `.litematic` 可能包含方块层以外的数据，重编码
`.litematic`（仅方块）才是公平基线。夹具见 [tests/fixtures/real/README.md](tests/fixtures/real/README.md)，
完整方法与边界见 [1.5 实施与基准结果](docs/design/api-performance-results.md)。

## 为什么用 SGPK（对比 `.mcstructure` / `.litematic`）

SGPK 不是「又一个 NBT 结构文件」，而是为**投影库、转换工具和跨语言服务**设计的容器格式。
下面按格式机制逐项对比；`.mcstructure` 是基岩版结构方块/结构命令使用的格式，
`.litematic` 是 Java 版结构存档格式。

### 总览

| 维度 | SGPK | `.mcstructure` | `.litematic` |
|---|---|---|---|
| 目标版本 | Java / 基岩（结构级 `edition` 段） | 仅基岩 | 仅 Java |
| 文件组织 | 单文件**多结构** + 结构级元数据 | 单结构 | 单 schematic，多 region |
| 压缩 | 每包独立 raw deflate + 区块记录模式选择 | 无压缩 NBT | 整文件 gzip |
| 随机访问 | manifest 记录区块 bitmap / pack 偏移；按结构解码 | 必须整体解析 NBT | 必须整体解压并解析 NBT |
| 完整性 | header CRC + 每段 CRC32 | 无内建段级校验 | 整文件 gzip CRC |
| 单结构规模 | 64 位格数，只受内存限制 | 受结构方块保存上限约束（64×256×64 量级） | 受 Java 堆与整文件解析限制 |
| 方块实体/物品 | 原始 BE NBT + 可选结构化 `items` 段 | `block_position_data` | `TileEntities` |
| 液体 | 独立附加层段（type 6） | `block_indices` 第二层 | 方块状态（如 `waterlogged`） |
| 调用接口 | 稳定 C ABI + C++ 库 + 多语言参考实现 | 自行解析 NBT | 自行解析 NBT |
| 规范/许可 | 独立规范与实现，MIT | 基岩内部格式，社区文档 | Java 社区结构格式 |

### 1. 单文件多结构，结构级元数据

`.mcstructure` 为基岩版的原生结构数据且在结构方块内有导出限制；`.litematic` 虽然可以有多个 region，但它们仍属于同一个 schematic，没有「每个文件独立的版本方言/物品/方块实体」这一层。

SGPK 的 manifest 按结构记录 `name` / `min` / `size` / `cells` / `flags` / 区块索引，
1.2 起还有结构级 `edition`（Java/基岩）、`editionVersion` 与来源包名。一个文件可以同时
封装独立结构，读取端按结构解码，不需要关心其它结构的方块或附加数据。

### 2. 压缩：分段 deflate + 数据相关模式

- `.mcstructure` 是**未压缩 NBT**：每个格按调色板下标存 32 位整数；体积随格数线性膨胀。
- `.litematic` 是**整文件 gzip**，压缩前需要把全部 region 的 NBT 解出来；压缩率依赖
  gzip 对整条字节流的匹配能力。
- SGPK 写入端按未压缩字节数自动切包（默认 1 MiB），**每个包独立 raw deflate**；
  包内以 16³ 区块为单位，按数据形态选择：均匀、局部调色板位打包、线性 RLE、列式 RLE、
  包内引用、稀疏列表、全局调色板位打包，以及结构级整条位打包兜底。

因此对重复、稀疏、薄片、分层结构，SGPK 通常比「整文件 gzip」更小；对高熵数据，
最终仍是 deflate 类压缩，最多与 gzip 持平，格式并不保证压缩率一定更高。

### 3. 完整性校验更细

`.mcstructure` 的 NBT 没有段级校验；`.litematic` 只有 gzip 自己的整文件 CRC，
任意一个字节损坏通常只能整文件报错。

SGPK 在 header 记录 CRC32（前 60 字节），段表每项记录**该段存储字节的 CRC32**，
解压后还要核对原始长度。损坏可以定位到具体段，工具可以只报告/跳过坏段，
不会把整文件当成不可用；读取端也会拒绝异常膨胀的压缩数据，避免压缩炸弹。


### 4. 随机访问与内容掩码

`.mcstructure` / `.litematic` 都是「整棵 NBT 树」：想读取任意一个方块，必须先把
整个文件（以及 gzip 流）读完、建出 NBT 树。

SGPK 的格式设计允许按结构/区块定位：

- manifest 记录每个结构有哪些 16³ 区块、对应哪个 pack、包内偏移；
- 每个 pack 独立压缩，结构可以跨包；
- 读取掩码（`SGPK_CONTENT_BLOCKS` / `BLOCK_ENTITIES` / `ITEMS`）允许调用方只加载方块，
  不解析方块实体或容器物品；
- 解码按结构进行，不需要先构造完整 NBT 树。

当前 1.5 的 `Archive` 读取端只读 header、段表、manifest 和显式请求的元数据；pack 在
访问区块时才读取、校验并按 LRU 缓存。`visitChunks` 可逐 16³ 区块消费，不生成整网格；
`decode` 只在明确请求时物化。平铺（mode 5）记录是格式级例外，必须整体解压后再切片。

### 5. 版本方言与内容分层

基岩格式只能表达基岩方块；Java 格式只能表达 Java 方块。跨版本转换通常需要外部工具
先解析 NBT，再按映射表重建。

SGPK 把版本信息放进结构级 `edition` 段，并分别保存：

- 方块 palette + 网格（两种版本都统一为「命名空间 ID + 状态」）；
- 原始方块实体 NBT（type 7，按 edition 解释字节序与结构）；
- 可选的容器物品结构化段（type 9：槽位 / 物品 ID / 数量 / damage / 附加 NBT）；
- 独立液体附加层（type 6）。

这让 Java ↔ 基岩的转换可以在「同一套结构模型」上做，而不是在两种 NBT 之间来回翻译。
SGPK 本身不维护映射表，转换由独立项目负责；但格式已经为转换保留了必要信息。

### 6. 规模：不是「结构方块」的量级

`.mcstructure` 受结构方块保存上限约束（常见为 64×256×64 量级）虽然其插件允许保存更大范围,但同样的存在不压缩造成的线性增长；
`.litematic` 虽然可以更大，但每次操作都要整文件解压/NBT 解析，规模上去后内存和解析时间
都会成为瓶颈。

SGPK 的单结构格数是 64 位计数，分块记录带裁剪尺寸，单个文件可装多座结构；
分块/稀疏/位打包等模式让「大而空」或「大量重复」的结构不会退化成每格一个 32 位整数。
实际能装多大只取决于内存和压缩后体积，而不是固定的 64×256×64。

### 7. 独立规范、稳定 C ABI、跨语言

`.mcstructure` / `.litematic` 没有面向第三方库的稳定读写 API：每个工具都要自己实现
NBT 解析和格式细节，版本一变就各自修补。

SGPK 自带：

- [格式规范](docs/format.md)（唯一权威，不依赖某个模组的源码）；
- 稳定 C ABI（`include/sgpk.h`）+ C++ 库（`include/sgpk/`）；
- Python / JS / Rust / Go 参考实现；
- 每个段、每个模式都有明确的兼容规则，新增内容作为可选段发布，旧读取端可忽略。

对本项目之外的插件/工具，接入成本是「链接一个静态库」，而不是「再写一遍 NBT 结构解析」。

### 8. 可扩展性

SGPK 的 1.x 规则是：主版本不变、只加可选段；读取端必须接受更高 minor 并忽略不认识的段。
1.2 的 `edition` / `items` 就是这样加进来的：旧读取端仍能读方块，新读取端可以按需使用
新内容；写入端不写新段时输出等价于旧版文件。

`.mcstructure` 的字段由基岩版本决定，`.litematic` 由 Java 端结构版本决定，第三方无法
在不影响既有工具的前提下扩展。

### 9. 实际表现

SGPK 不是所有场景都占优：

- 如果目标就是「游戏内结构方块直接加载」，`.mcstructure` 是原生选择；
- 如果只在 Java 端使用 `.litematic`，它是现成选择；
- SGPK 需要转换器/工具才能与这两个生态互通；
- 高熵数据上 SGPK 的压缩率不会显著超过通用 gzip；
- 方块实体原始 NBT 跨版本并不通用，跨版本仍需转换层；
- 平铺（mode 5）记录无法局部解压；其余记录可按区块读取，`Stream` 写端不会生成平铺记录。

**适合 SGPK 的场景**：大型投影/结构库、需要单文件多结构、跨语言工具链、
Java↔基岩转换管线、需要段级校验和稳定 C ABI 的宿主（插件/服务端/桌面工具）。

## 设计要点

- **单文件多包**：写入端按未压缩字节数自动切包（默认 1 MiB），每包独立 CRC；manifest 记录区块对应的包与偏移，区块记录按需解码。
- **分块 + 结构级兜底**：默认 16³ 区块记录（带裁剪尺寸 `dx,dy,dz`，支持均匀 / 位打包 / RLE / 列式 RLE / 稀疏 / 全局调色板等模式）；结构较小时也会比较「整条位打包」，按压缩后大小取小。
- **规模**：单结构格数只受 64 位计数限制，没有固定的结构体积上限。
- **压缩率是数据相关的**：重复 / 稀疏 / 薄片数据通常优于 `.litematic`，高熵数据最多持平；库不对此作绝对承诺。
- **跨语言一致性**：格式细节只写在规范里；`reference/` 下各语言实现与 C++ 写入端可互相读写，示例文件见 `examples/`。
- **1.2 可选扩展**：版本方言（Java / 基岩）、容器物品结构化存储；不写新段时输出与 1.1 等价，旧读取端忽略新段即可读方块。
- **内容选择**：C ABI / C++ 提供读取/写入掩码（只读方块、含方块实体、含容器物品、全部），
  不需要的内容不解析/不驻留/不写出。

## 加入我们

- 您可加入QQ群1139160562与我们交流,也可提交PR

## 许可

MIT License，见 [LICENSE](LICENSE)。内置的 miniz（raw deflate / inflate / CRC32）为 public domain / Unlicense，
见 [prebuilt/windows-x64/THIRD_PARTY_NOTICES.md](prebuilt/windows-x64/THIRD_PARTY_NOTICES.md)。

本项目不包含、也不链接任何外部项目代码；库本身只依赖标准库与 miniz。
