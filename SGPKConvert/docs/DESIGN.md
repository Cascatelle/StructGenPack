# SGPKConvert 设计

> 状态：MVP 已实现（方块层，Java `.sgpk` → 基岩 `.sgpk`）。
> 归属：放在 StructGenPack 仓库的 SGPKConvert 子目录，独立编译；不编进 SGPK 静态库或 StructGen 库。

## 1. 定位

转换器的唯一职责：

```text
Java 版结构数据（.sgpk；后续支持 .litematic）
  → 读取方块 palette/grid（SGPK 读取掩码：只取 Blocks）
  → StructGen ReleaseBlockMap：按 Java 源版/Bedrock 目标选择，Java 名/状态 → 基岩名/状态
  → 写出基岩版 .sgpk（edition=bedrock，只写 Blocks）
```

库的分工：

| 组件 | 职责 |
|---|---|
| SGPK（MIT） | 格式、读写、内容掩码；不关心映射 |
| StructGen（MIT） | `data/blockmap/` 映射数据与 `ReleaseBlockMap` 查询/方块句柄 API |
| SGPKConvert | 把两者接起来 + CLI + 报告 |

## 2. 依赖

- `StructGen.lib`（`mods/StructGen/build/windows/x64/release/`）
  - include：`mods/StructGen/src`
  - 运行期映射数据：`mods/StructGen/data/blockmap/`
- `sgpk.lib`（`mods/StructGenPack/prebuilt/windows-x64/lib/`）
  - include：`mods/StructGenPack/include`
- xmake 包：`fmt 11.2.0`、`nlohmann_json v3.12.0`（StructGen 的依赖）
- 运行库 `/MD`、C++20

## 3. 转换算法

```text
读取输入 Reader（mask = Blocks）
对每个结构：
  1. 校验 edition：Java，或调用方用 --source-edition java 声明；1.2 优先按
     `editionVersion` 匹配 SG Java 档位，旧文件要求 --java-version
  2. 构造输出 palette（0 号固定 minecraft:air）
  3. 逐个输入 palette 项调用 ReleaseBlockMap 方块句柄的 translate(states)：
       Candidate/Rail → 目标 (name, states)，去重复用
       Filtered       → 映射到 air（结构性方块，不写世界）
       Dropped        → 映射到 air（air 变体）
       Unmapped/ContextRequired/UnknownInput → 按策略 fail / stone / air / keep
  4. 解码 grid，把 0..N-1 重映射到输出 palette；-1 保持默认
  5. 写出 StructureInput（edition=bedrock）
写出（mask = Blocks，不写 BE/items）
```

### 3.1 未知策略

| 策略 | 行为 |
|---|---|
| `fail`（默认） | 遇到 Unmapped 立即失败，退出码 3 |
| `stone` | 用 SG 映射 fallback（当前为 `minecraft:stone`）替换 |
| `air` | 替换为空气 |
| `keep` | 保留 Java 原名/状态（目标端可能无效，仅调试用） |

### 3.2 计数与退出码

每个结构统计：`mapped`（candidate + rail）/ `filtered` / `dropped` / `unknown`
（含 context_required）/ `context_required`。`state_drop` 需要旧 BlockMap 的 droppedKeys；
新 ReleaseBlockMap 不提供该诊断，因此不再报告。

| 退出码 | 含义 |
|---:|---|
| 0 | 成功 |
| 1 | 参数错误 |
| 2 | 映射表/输入/输出错误 |
| 3 | 未映射/严格模式失败 |

## 4. 范围

### 做

- 方块 ID + 状态转换（现有 blockmap）
- 基岩 `.sgpk` 输出（edition=bedrock）
- 旧 1.1 文件用 `--source-edition java --java-version <id>`
- 未知策略、统计、strict

### 不做（本阶段）

- **物品转换**：完全不做（项目决定）；读取掩码不取 items
- 方块实体/实体：不读、不写、不转换
- 映射表扩展/补全：映射数据归 StructGen，视为完整

## 5. 后续阶段

### Phase 2：`.litematic` 输入

当前只接 Java `.sgpk`。`.litematic` 是 Java 大端 NBT，需要新增：

1. litematic NBT 读取（palette/regions/block entities）
2. 与现有 palette 映射复用
3. 输入抽象：`SourceStructure { palette, grid, min, size }`

### Phase 3：液体层（已实现）

SGPK 的 liquid 段 = 基岩**附加层**（`getExtraBlock` / `setExtraBlock`），不是方块状态。

- Java `waterlogged=true` → 主层照常映射（丢掉 waterlogged 状态键）+ 该格写 water 附加层；
- 隐含水层方块（`kelp`、`kelp_plant`、`seagrass`、`tall_seagrass`、`bubble_column`）
  → 主层方块 + water 附加层；
- 水面/岩浆等主层液体方块仍按普通方块映射（不写附加层）；
- 附加层目标：`minecraft:water[liquid_depth=0]`，与 StructGen `tools/blockmap` 的规则一致。

该判定由 StructGen 负责：`ReleaseTranslation::extra`（`ReleaseBlockMap.h`）返回附加层目标
（`minecraft:water[liquid_depth=0]`）；转换器只按返回值写 SGPK liquid 段，不再内置规则。
与 `tools/blockmap` 的 `WATER`/`java_extra_rules.py` 约定一致。

### Phase 4：投影加载接入

转换器输出 `.sgpk` 后，由 LitematicaBE 等调用方加载；转换器不直接操作世界。

## 6. 已知限制

- 输出 `editionVersion = 0`（未知）；映射表目标版本当前按 BDS 1.26.60.6 处理，
  后续可从 StructGen 映射元数据带出目标版本。
- 新映射不报告旧 BlockMap 的 `state_drop`；未映射/上下文依赖会计入
  `unknown`/`context_required`。
- `keep` 策略写出的 Java 名不是合法基岩 ID，仅供排查。

## 7. 构建布局

```text
mods/StructGenPack/SGPKConvert/
├── xmake.lua
├── src/main.cpp
├── README.md
└── docs/DESIGN.md
```
