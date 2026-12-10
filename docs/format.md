# SGPK 格式规范（1.2）

SGPK 是单文件、可随机访问的投影/结构存档格式：一个文件里可以封存多个结构，
每个结构由若干「包（pack）」组成，结构内部按 16³ 区块记录编码，读端可以只解码需要的部分。

本规范是唯一权威。参考实现见 `src/`，各语言实现见 `reference/`。

## 1. 基本约定

- 所有整数均为**小端**。
- 浮点不使用；坐标/尺寸为有符号 32 位，格数/计数用无符号 64 位或 varint。
- `varint`：LEB128 无符号变长整数（与 protobuf 相同，最多 10 字节）。
- `shortstring`：`u16` 字节长度 + UTF-8 字节。
- CRC32：zlib 多项式（IEEE），对**压缩后的存储字节**计算。
- 压缩：raw deflate（RFC 1951，无 zlib 头/尾，windowBits = -15）。
- 结构线性下标（`cell`）：`x · sizeY · sizeZ + y · sizeZ + z`，`x` 最慢、`z` 最快。
- 集合顺序：manifest 中的结构顺序即结构下标顺序。

## 2. 文件布局

```text
┌─────────────────────────────┐
│ header（64 B）               │
├─────────────────────────────┤
│ section table（40 B × N）    │
├─────────────────────────────┤
│ section 数据（各自 deflate） │
└─────────────────────────────┘
```

header 的 64 字节：

| 偏移 | 大小 | 字段 | 说明 |
|---:|---:|---|---|
| 0 | 4 | magic | `SGPK` |
| 4 | 2 | major | 当前 `1` |
| 6 | 2 | minor | 当前 `2` |
| 8 | 4 | headerSize | 固定 64 |
| 12 | 4 | flags | 保留，0 |
| 16 | 8 | fileSize | 整个文件字节数 |
| 24 | 4 | sectionCount | 段表项数 |
| 28 | 4 | reserved | 0 |
| 32 | 8 | manifestOffset | manifest 段数据偏移（信息性） |
| 40 | 8 | manifestSize | manifest 段原始大小（信息性） |
| 48 | 4 | headerCrc | 前 60 字节（本字段置 0）的 CRC32 |
| 52 | 4 | reserved | 0 |
| 56 | 8 | reserved2 | 0 |

读取端必须校验 magic、major、headerSize、fileSize == 实际大小、headerCrc；
其余字段可忽略。

## 3. 段表

每项 40 字节：

| 偏移 | 大小 | 字段 |
|---:|---:|---|
| 0 | 4 | type |
| 4 | 4 | flags（0） |
| 8 | 8 | offset |
| 16 | 8 | storedSize（压缩后） |
| 24 | 8 | rawSize（解压后） |
| 32 | 4 | crc32（对 stored 字节） |
| 36 | 4 | reserved（0） |

段类型：

| type | 名称 | 内容 |
|---:|---|---|
| 1 | manifest | 结构目录与区块索引 |
| 2 | palette | 每个结构的调色板 |
| 4 | pack | 区块记录/整条记录的字节流，可有多段 |
| 6 | liquid | 附加层（水/岩浆），可选 |
| 7 | blockEntity | 方块实体原始 NBT，可选 |
| 8 | edition | 版本方言（Java/基岩）与来源，可选 |
| 9 | items | 容器物品的结构化列表，可选 |

读取端按段表顺序收集 type 4 段作为 pack 0、1、2…；manifest 中的 pack 下标即这个顺序。
没有 liquid / blockEntity / edition / items 段时视为对应数据为空（Unknown / 无物品）。

## 4. manifest（type 1）

```text
u16 major           // 1
u16 minor           // 1
u16 structureCount
per structure:
    shortstring name
    i32 min[3]
    i32 size[3]
    u64 cells        // 非默认格数
    u8  flags        // bit0 = 整条模式
    u32 chunkCount   // 分块模式下的区块数；整条模式写 0
    if flags bit0 == 0:
        u8  bitmap[ceil(gx*gy*gz/8)]
        refs...
    else:
        varint packId
        varint offset
```

区块网格由 `min`/`size` 推出（`floorDiv16` 向下取整）：

```text
 cx0 = floor16(min.x)             cx1 = floor16(min.x + size.x - 1)
 gy/gz 同理，gx = cx1 - cx0 + 1
```

**bitmap** 的第 `bit` 位置 1 表示该区块存在，`bit` 顺序：

```text
 bit = ((cy - cy0) * gz + (cz - cz0)) * gx + (cx - cx0)
```

字节内 LSB 优先（`bitmap[bit/8] & (1 << (bit%8))`）。

**分块引用**（按 bit 从小到大的顺序逐个写）：

```text
varint packDelta
varint offsetField
```

读端维护 `previousPack` / `previousOffset`（结构开始时均为 0）：

- `packDelta == 0`：`pack = previousPack`，`offset = previousOffset + offsetField`
- `packDelta != 0`：`pack = previousPack + packDelta`，`offset = offsetField`（包内绝对偏移）

**整条模式**（flags bit0 = 1）：`packId` 是绝对 pack 下标，`offset` 是包内绝对偏移，
指向一条 mode 5 记录。

manifest 的 `chunkCount` 必须等于 bitmap 中置 1 的数量（整条模式为 0）。

## 5. palette（type 2）

按结构顺序，每个结构：

```text
u32 itemCount
per item:
    varint commonPrefixLen
    varint suffixLen
    u8 suffix[suffixLen]      // 与前一条序列化结果的公共前缀之后的字节
```

条目序列化内容（即 suffix 所指的完整字节）：

```text
shortstring blockName
u16 stateCount
per state:
    shortstring key
    u8 type          // 1=Byte 3=Int 8=String（沿用 NBT 类型号）
    shortstring value
```

0 号调色板项必须是默认方块（通常是 `minecraft:air`），网格中的 `-1` 读回时映射到它。
单结构调色板项数上限 65535。

## 6. 区块记录（pack 内）

每条记录头：

```text
u8 mode
u8 dx
u8 dy
u8 dz
```

`dx,dy,dz` 是该记录与结构相交的裁剪尺寸（1..16），只编码 `dx*dy*dz` 格；
格内顺序为 `(y*dz + z)*dx + x`（y 最慢、x 最快）。

| mode | 名称 | 负载 |
|---:|---|---|
| 0 | 均匀 | `u32 globalPaletteId` |
| 1 | 局部调色板位打包 | `u16 count`, `varint globalId[count]`, `u8 width`, 位打包 |
| 2 | 线性 RLE | `(varint run, varint localIndex)*` |
| 3 | 列式 RLE | 按 `z`、`x` 遍历，每列 `(varint run, varint localIndex)` 覆盖 y |
| 4 | 包内引用 | `varint offset`（指向本包内较早的一条内联记录） |
| 6 | 稀疏列表 | `u16 count`, `(varint cellIndex, varint globalId)*` |
| 7 | 全局调色板位打包 | `u8 width`, 位打包 |

位打包（mode 1/5/7）均为 LSB 优先：从低位开始取 `width` 位，取满 8 位写一个字节。

mode 1 的 `width = ceil(log2(count))`；mode 7 的 `width = ceil(log2(调色板项数))`。

## 7. 整条记录（mode 5）

结构级兜底：不切区块，把整个体积按线性顺序位打包。

```text
u8 mode = 5
u8 width = ceil(log2(调色板项数))
位打包 bytes        // 共 size.x*size.y*size.z 个值
```

值 0 表示默认方块；其余是全局调色板下标。

## 8. pack 与分块

- 每个 pack 是一段连续字节，里面按 manifest 的 bit 顺序依次排列区块记录。
- 写端按未压缩累计字节达到 `packTarget`（默认 1 MiB）时切新包；切包时机不影响读端。
- 同一结构可以跨多个 pack；不同结构也可以共用一个 pack。
- mode 4 引用只能指向**同一个 pack 内较早**的记录。

## 9. 附加层（type 6）与方块实体（type 7）

两个段都按结构顺序；没有数据的结构写计数 0。

附加层：

```text
u32 count
per entry:
    varint cell
    varint paletteId
```

方块实体：

```text
u32 count
per entry:
    varint cell
    varint nbtLen
    u8 nbt[nbtLen]
```

`cell` 越界或 `paletteId` 超出调色板视为文件损坏。

## 10. 版本方言（type 8）

可选段，按结构顺序，每个结构：

```text
u8  edition          // 0=unknown, 1=java, 2=bedrock
u8  flags            // bit0=带 editionVersion；bit1=带 sourcePack
if flags & 1:
    u32 editionVersion
if flags & 2:
    shortstring sourcePack
```

- 段缺失 = 所有结构 `edition=unknown`。
- `editionVersion`：Java 写 `MinecraftDataVersion`（如 4790）；基岩写方块调色板 `version`
  （如 18168865）。用于选择映射表与解释物品附加数据。
- `sourcePack`：addon/mod 包名，仅作来源标记，不要求目标端安装同名包。
- 该段不改变 palette 语义；读取端按 edition 解释方块 ID/状态与方块实体 NBT。

## 11. 容器物品（type 9）

可选段，按结构顺序，只记录容器方块里的物品：

```text
per structure:
    u32 containerCount
    per container:
        varint cell          // 结构线性下标
        u32    itemCount
        per item:
            varint slot      // 0xFFFF = 无槽位
            shortstring itemId
            u16 count
            u16 damage       // 0xFFFF = 未知/不适用
            varint dataLen
            u8 data[dataLen] // edition 原生物品附加 NBT
```

- `data` 的字节格式由 `edition + editionVersion` 决定（Java 大端 NBT，基岩小端 NBT）。
- 该段是与方块实体段（type 7）并行的结构化视图，不要求与 BE 原始 NBT 逐字节一致。
- 读取端优先使用 items 段；缺失时可以自行解析 BE NBT，但格式库不提供通用 NBT 解释。
- `cell` 越界视为文件损坏。

## 12. 写端策略（非强制）

规范只约束字节格式，不强制编码选择。当前 C++/参考实现的选择：

- 结构体积 ≤ 200 万格且调色板 ≤ 1024 项时，同时计算「分块」与「整条」，按 deflate 后大小取小；
  体积更大时用整条原始大小做代理估算，避免为必输候选付出压缩成本。
- 调色板 > 1024 项时不做整条比较（单格位宽过高）。
- 区块内位打包总是生成；RLE/列式 RLE/稀疏/全局位打包按启发式尝试，取最小者。
- 包内完全相同的记录用 mode 4 引用去重。

读端不得依赖以上选择，只能按记录头解释。

## 13. 规模与限制

| 项 | 限制 |
|---|---|
| 单文件结构数 | `u16`（manifest） |
| 单结构体积 | 受 64 位计数限制；实际受内存约束 |
| 单结构调色板 | 65535 项 |
| 区块尺寸 | 1..16（按结构边界裁剪） |
| 位打包 width | 1..16 |
| 压缩 bomb 防护 | 段 rawSize 与解压结果比对 |

## 14. 版本历史

- **1.0**：header/段表/manifest/调色板/均匀-位打包-RLE-列式 RLE/包内引用/多包。
- **1.1**：区块记录带裁剪尺寸 `dx,dy,dz`；结构级整条模式（mode 5）；稀疏（6）与全局位打包（7）；
  附加层段（6）与方块实体段（7）。
- **1.2**：新增可选段 `edition`（8，版本方言）与 `items`（9，容器物品）；
  原有 header/manifest/palette/pack/区块记录格式不变。

兼容规则：

- 主版本只在**破坏性变更**时增加；读取端只拒绝不同主版本。
- 次版本只做增量扩展：新增可选段或新模式。读取端**必须接受更高 minor**，
  忽略不认识的段类型；不得因为 minor 更高而拒绝文件。
- manifest、palette、pack 与既有区块模式的字节格式保持稳定；新能力通过段的存在性启用，
  而不是靠版本号做功能开关。
