# SGPKConvert

**独立转换器项目**：把 Java 版 SGPK 结构转换为基岩版 SGPK（方块层）。
放在 StructGenPack 仓库的 `SGPKConvert/` 子目录中独立编译，不编进 SGPK 静态库；
它同时使用 SGPK 与外部 StructGen：

```text
SGPK（MIT 库）        读写 .sgpk + 读取掩码
StructGen（MIT 库）   Java → Bedrock 方块名/状态映射（data/blockmap）
        ↓
SGPKConvert           独立可执行文件
```

## 当前能力（MVP）

- 输入：Java 版 `.sgpk`（`edition = java`；1.2 文件按 `editionVersion` 自动匹配 StructGen
  Java 正式版档位，旧 1.1 文件用 `--source-edition java --java-version <id>` 声明）
- 输出：基岩版 `.sgpk`（`edition = bedrock`，只写方块层）
- 映射：StructGen 的 `ReleaseBlockMap`（schema1/v1 与 schema2/v2 容器均可读取；v2 使用
  方块句柄和按组缓存）
- 读取时使用 SGPK 内容掩码，**只加载方块**，不读方块实体/物品
- 液体层：Java `waterlogged=true` 与隐含水层方块（海带/海草/高海草/气泡柱）写 SGPK
  附加层（`minecraft:water[liquid_depth=0]`），与 StructGen 的附加层约定一致
- 未知/过滤/丢弃方块会计数；`--strict` 下非 0 退出
- 未映射策略：`fail`（默认，直接报错）/ `stone`（用映射表 fallback）/ `air` / `keep`

## 构建

```bash
# 先构建两个依赖库（StructGen 默认在 StructGenPack 的兄弟目录，可用 STRUCTGEN_ROOT 覆盖）
cd mods/StructGen && XMAKE_STATS=false xmake -y
cd mods/StructGenPack && XMAKE_STATS=false xmake -y

cd mods/StructGenPack/SGPKConvert
XMAKE_STATS=false xmake -P . -y
# 产物：build/windows/x64/release/sgpkconvert.exe
```

## 用法

```text
sgpkconvert <input.sgpk> -o <output.sgpk> [options]

  --blockmap <dir>          StructGen data/blockmap 目录（也可用 STRUCTGEN_BLOCKMAP_DIR）
  --java-version <id>       Java 正式版 ID；1.2+ 可按 DataVersion 自动匹配，旧 1.1 文件必填
  --bedrock-version <id>    Bedrock 目标版本（默认读 release_targets.json 的 default）
  --source-edition java     输入没有 edition 段时声明源版本（目前只支持 java）
  --policy fail|stone|air|keep
                            未映射方块策略（默认 fail）
  --strict                  有过滤/丢弃/未知时返回非 0
```

示例：

```powershell
./build/windows/x64/release/sgpkconvert.exe java.sgpk -o bedrock.sgpk `
  --blockmap ../../StructGen/data/blockmap --java-version 1.20.1
```

1.2 文件带 `editionVersion` 时可以不传 `--java-version`，转换器读取目标索引的
`dataVersion` 自动选择唯一档位；不唯一或缺失时要求显式指定。结构统计输出为
`mapped / filtered / dropped / unknown / context_required / liquid`；v2 的
`ReleaseTranslation` 不携带旧 `BlockMapResult::droppedKeys`，因此不再报告 `state_drop`。

## 范围

| 内容 | 状态 |
|---|---|
| 方块 ID/状态 | ✅ MVP |
| 液体层（waterlogged / 隐含水层） | ✅ 写 SGPK type 6 水层 |
| 方块实体/容器物品 | ❌ 不做（按项目决定，item 转换完全不做） |
| 实体 | ❌ 不做 |
| `.litematic` 输入 | ⏳ 下一阶段（当前只接 `.sgpk`） |
| 映射表扩展 | ❌ 不做（映射数据视为完整，归属 StructGen） |

## 文档

- [设计](docs/DESIGN.md)
- 映射数据：[StructGen `data/blockmap`](../../StructGen/data/blockmap)
- 格式：[SGPK 格式规范](../docs/format.md)
