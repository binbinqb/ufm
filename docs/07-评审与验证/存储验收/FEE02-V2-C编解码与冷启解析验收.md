# FEE02 V2 C 格式编解码与只读冷启解析验收

**2026-12-26 · 独立 C 候选 · 基线 47d20f9。** 本轮只新增私有 V2 模块与 Host 夹具；生产 V1 的源、配置、公共接口、工程清单和 SDK/reg 保持不变。没有介质分配、实物写擦、产品 V2 激活或 NVM 冗余事务变更。

## 1. 实现范围

| 新增文件 | 责任 |
|---|---|
| `src/mid/nvm/fee/v2/fee_v2_format.h` | 私有数据类型、调用契约、只读媒体接口 |
| `fee_v2_format.c` | CFG2/PRE2/SEA2/REC2/SET2、小端序、软件 CRC32、配置及容量校验 |
| `fee_v2_scan.c` | 区头双镜像、固定槽重放、原始载荷/缺席键校验、三区角色 |
| `scripts/tests/fee_v2_codec.c` | 真实 C 的 Host 入口、只读介质夹具 |
| `scripts/tests/test_fee_v2_codec.py` | 独立 Python 模型和黄金字节差分 |

~~~text
fee_v2_mount(cfg, io, map, capacity, result)
  ├─ config_validate (非法→零介质访问)
  ├─ scan_zone × 3 (复用同一 map)
  │   └─ 独立双头 → 固定槽 → REC2 → SET2
  ├─ classify_mount → checkpoint_equal
  │   └─ 父区最新 map ↔ 子区初始快照（逐键存在性与原始字节）
  └─ 重放当前区，匹配证据后交付单份 map
     当前身份无法证明 → 清 map，仅记录历史位置
~~~

`CURRENT`、`PRECOMMIT_PENDING`、`RETIRE_PENDING` 只是本次稳定视图的读取及角色证据，均不授权任何编程、擦除或自动修复。`closed_tail` 单独记录已验证但封闭的尾部。调用者提供真实 map 容量、稳定媒体视图及 checked read/probe；失败可污染临时读取缓冲，不能作为可信字节使用。区扫描是同步、有界的候选接口，后续接入前台前仍需按实际调度预算拆分步骤。

## 2. 独立审查

| 检查 | 结论 |
|---|---|
| 固定8B/16B/64B 字节布局、端序、区内偏移及 CRC32 | 与 V2 规范和黄金向量一致 |
| 静态全配置键与最大 pending 容量、边界和索引顺序 | 拒绝非法配置及冲突；回调访问范围与 phrase 探测对齐受控 |
| 最新性与未知介质区分 | raw FF 与物理 blank 独立；不确定只给历史证据或不可读 |
| 三区父代与最老区身份 | 完整键集合含缺席键及原始数据比较，返回角色而非擦除许可 |
| 代码规范 | 英文 Doxygen、调用关系、单 map、32B 工作缓冲，无堆分配、三目或额外设备层 |

独立功能和规范审查均通过；格式编解码、扫描、Host 夹具职责分明。用实际回调错误、部分写坏的读取目标缓冲及无效 probe 枚举复核失败路径。现有 V1 的 `fee/Makefile` 只列 `fee.o fee_initialization.o`；V2 位于未被导出或构建遍历的私有子目录。

## 3. Host 证据

在隔离工作树运行（仓库根目录）：

~~~text
python -B -m unittest discover -s scripts/tests -p test_fee_v2_codec.py -v
~~~

GCC C99 使用 `-pedantic -Wall -Wextra -Werror -O0`，独立实际 C 6/6 通过。Python 字节模型 13/13、FEE01 抽象模型 16/16、既有 V1/FEE/NVM/Flash 五个方法均通过；合计 40/40，非实物测试。UBSan 运行库独立探测不可用，未假称 sanitizer 通过。

| 实际 C 对照项 | 场景组合 |
|---|---:|
| 首次初始化切点 | 263 |
| 单记录追加切点 | 75 |
| GC 切点 | 177 |
| 字节/代际扰动 | 300 |
| 物理 blank 证明、读取或探测故障 | 10 |
| 容量、回放、隐藏索引与 genesis 边界 | 4 |
| 逐字节头部突变 | 64 |
| 编码参数拒绝 | 7 |
| 配置拒绝（零 I/O） | 10 |

以上为有限场景组合，可能生成相同介质字节，不是唯一镜像数或实际 bit 级掉电覆盖率。测试还核对每区分类、角色、最新 key/data/slot 位置、有效映射与 canary、拒绝后零越界和模拟介质未改变。Python 字节模型的物理判空 oracle 是可控假设，不能替代真实 Read1s/ECC 验证。

- 独立黄金数据：配置CRC32 `D4C0749B`、记录CRC32 `9DCAC45B`、清单CRC32 `028BC38B`，全部64B头及16B索引相符。
- 归档生产候选 SHA256：format.c `c00278b87a171c04f4913a64e134e67a7bc5eec9a530a1a54c6077fb49686ccf`、format.h `97b05de74175da02b1b0d1edbe5512964c197a30513f223cab94974d93936557`、scan.c `4cdaa7f61f312f646505d743c314445a3f060e0379a66126c28ca2b9f6f32e32`。
- 测试文件仅规范化 LF 和末尾空行后再运行 6/6，最终 harness C `9dfc16f84cb52bdc25292d407baef87c2982b8b15974e8688f2402d0ba652695`、Python `afe4085aff4df1760413a7dc97a3f144a8bea3f4d67fa6d2cc7fca1087b0fef5`；独立实际 C + byte-model 日志 SHA256 `3b4876d1287e31846ecf691f7205aac4e8f10f2486ab348404d628749802940a`。

## 4. 目标编译与现有产品

真实 Arm Compiler for Embedded 6.24，Cortex-M4 / C99 / `-O2 -ffreestanding -Wall -Wextra -Werror -pedantic`，两个独立 V2 C 单元均编译成功，日志无错误或警告。format.o=12064B，scan.o=9496B，这是可重定位 ELF 文件字节大小，不是最终 ROM、运行栈或量产占用。

现有五个正式/试点预置顺序隔离构建，与 SYS-FL01 同编译输入及配置对照（EVB 对照时固定原 `version.h`，正常生成版本信息另保留）：

| 目标 | 编译单元 | 错误/警告 | Code / RO / RW / ZI（B） | 对照 HEX |
|---|---:|---|---|---|
| EVB（cvm0146） | 118 | 0/0 | 226188 / 13140 / 2624 / 23636 | 相同 |
| TurnLamp | 80 | 0/0 | 90492 / 2436 / 488 / 9556 | 相同 |
| EVB Body Demo | 83 | 0/0 | 123024 / 3396 / 1088 / 10536 | 相同 |
| A1 | 85 | 0/0 | 130108 / 3444 / 1176 / 10556 | 相同 |
| A2 | 89 | 0/0 | 148812 / 4700 / 1176 / 10956 | 相同 |

五个产品实际源图、配置和资源数均等价，固定对照版本下 HEX 逐字节相同。链接符号均无 `fee_v2_`，证明 V2 未进入 V1 产品镜像。正常 Git 版本字符串变化可能改变正式 HEX；不据此承诺任何版本都恒定。实际目标报告 SHA256 `a0e1eee71e61e322f605b96a9cb87bff5aa8f54f54bce477de3f23bfd62a6b75`，冻结源快照 SHA256 `24a07ed0467e644ec14c588e9f9297d08ff9096fb1a8ed8f028e3cd6c46ecefe`；隔离构建前后主工作区不变，未烧录板卡。

## 5. 不在本轮验收中的内容

| 项目 | 实测结果 |
|---|---|
| V2 多页几何的真实 Host 镜像与全部撕裂前缀 | |
| 实际写入、前封独立读回、GC 分步与失败隔离 | |
| V1 只读迁移、g1 后受控补建 g2、未完成恢复 | |
| 真实 Flash Read1s/ECC、掉电写擦、耐久性 | |
| 裸机前台扫描时间/栈深及 NVM01 冗余事务 | |

每次命令步骤的真实回读与晚完成，需要在新运行状态机中验证。完全静默丢失最后一次提交的全部证据仍属于 V2 B 的故障合同边界，不能把 CRC 作为消失证据的检测器。现板 EEE 介质资格尚不符合，Flash05 及真实 V2 验收独立进行。

依据：[V2格式设计](../../03-框架设计/存储层/FEE02-V2介质格式设计.md)、[字节模型评审](FEE02-V2介质格式评审.md)、[Host实际C对照](../../../scripts/tests/test_fee_v2_codec.py)。下一步：先设计前台分步扫描/追加和受控 GC 迁移状态机，再按真实 C 故障模型与双审逐单元实现，不能直接把同步只读候选改为量产写擦任务。
