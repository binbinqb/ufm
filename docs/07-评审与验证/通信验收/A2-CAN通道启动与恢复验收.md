# A2 CAN 通道启动与恢复验收（软件及实板记录）

> **公开候选边界：** 下文为已记录的对应冻结候选历史证据；公开分单元候选不包含用户私有 GPIO 声明和独立共享通信矩阵变更。A2 洁净分单元链实际 cold Host 30/30 与板级源码模型 1/1 通过；最终 cold probe 独立目标构建见[S0–S2 洁净公开候选复验](../平台收缩验收/S0-S2-CVM0146单平台验收.md#7-洁净公开候选复验)；历史实板结果仅用于对应实测镜像，不自动成为新候选或全部产品的板测结论。原始设备日志、抓包和私有证据不随仓库发布。

**2026-12-25 | A2a/A2b 软件通过；实板观察到未获资格时 fail-closed，正常 POR 开门待验；A2c 物理停机与恢复未放行。** 验收对象为 CVM0146 独立 EVB 的冷启动探针，CAN0/CAN1；不是产品量产验收、实车验收或整机低功耗验收。对应[启动与旧责任隔离设计](../../03-框架设计/通信层/CAN通道启动与旧责任隔离设计.md)，在 [A0](A0-CanIf受管通道验收.md)、[A1](A1-CanSM-ComM受管直通验收.md) 的基础上增量验证。

## 1. 初版软件交付和可信边界

第 1–4 节保留首版镜像及软件验收时的证据；现场两轮结果、修正版本及当前门槛见第 5–8 节。下表的待验项指初版软件验收时点。

| 分项 | 软件验收结论 | 未验证或不承诺 |
|---|---|---|
| A2a 冷启动 | Host 实际板级适配代码模型和完整 Demo 集成通过；独立探针目标编译、链接与配置验证通过。仅允许证据充分的首次冷期，通道身份、reset flags、TJA standby pad readback、配置后状态、enable 后状态、实际开门代际均检查。 | 真实 POR/BOR、硬件状态/波形、MCU pad 与 TJA 内部状态一致性：实板待验。 |
| A2b 异常隔离 | CanSM 单一 owner 失效、CanIf sticky fault/epoch gate 和一次 CONTAIN、DBC/RTE 旧有效值撤销与通道隔离已由 Host 覆盖。 | 已交控制器邮箱旧 TX 的撤销、物理停机或总线静默，不可从软件门关闭或 STB pad 高电平推断。 |
| A2c 停机与恢复 | 实际板级角色 PREPARE 无副作用返回 UNSUPPORTED；ABORT/COMMIT/POLL 返回 UNKNOWN；不伪造 STOPPED、NO_CONFIRMED 或 OLD_ISOLATED。Host 仅证明合同与模拟边界。 | 实际自动 Bus-Off 恢复、旧责任隔离、控制器停止/低功耗及唤醒仍是开放项。 |

正常首次证据链：

~~~text
最近复位来源 + 首次通道资格
    → TJA STANDBY / checked STB pad
    → 原厂 CAN 配置 / ERROR_ACTIVE / generation
    → CanIf attach（CLOSED）
    → TJA NORMAL / checked pad + status
    → CanIf open_epoch：实际状态、generation、sticky、软件 fence
    → CanSM AVAILABLE / FULL / epoch valid
~~~

任何证据不确定则保守拒绝；尚在旧责任中的通道不自动重新开放。故障后的 STB pad 观察仅为 containment 结果，不代表 OLD_ISOLATED。其他通道在其独立资格仍有效时可以继续。

## 2. Host 与双独立审查

以下计数均按对应测试范围单独报告，不累加相互包含的测试。板级模型编译真实 board_cfg.c；硬件操作替身的结果不是硅片或总线的测量。

| 验收项 | 结果 | 关键判据 |
|---|---|---|
| 板级模型 | 200 场景通过 | CAN 身份、reset flags 正/反条件、STB pad 读回失败、初始化/状态/enable 失败、单次 containment、unsupported/unknown 无伪成功；native / short-enum ABI。 |
| A2 集成 | 30/30 通过（两 ABI 各 15） | 真实 main/comm、CanSM/ComM、CanIf/CanBuf、DBC/RTE、APP；冷启许可、unproven、attach/enable/开门竞争、generation gap、Bus-Off、TX 阶段短断档、失败或 commit 边界等。 |
| scripts/tests | 45/45 | 最终全量 Host 回归，含底层、存储模型及板级配置。不是实板测试。 |
| 独立配置 CLI | 28/28 | 命名 probe 单独允许，拒绝其他任务/附加 Console 模式、缺管理/驱动依赖、非规范 watchdog、shell/storage 等；正常配置仍可进入实际构建。 |
| A1 受管 Demo | 42/42 | A1 默认物理冷启仍 UNPROVEN；原受管直通 Host 逻辑及旧数据失效走查通过。 |
| 原 Demo Host | 52/52 | 保持原业务策略和默认产品行为；wire golden 向量未变。 |
| DBC 工具全量 | 36/42 | 6 项既有失败与 A2 前基线一致；未声称全量绿，也未借本轮改生成器。 |

两个独立审查分别复核功能/并发及轻量化、代码风格与 Doxygen，并检查第 4 节所列最终七项生产输入和六项测试输入。最初目标配置检查有真实红例：`scripts/prj.py check .config` 对 `CONFIG_EVB_BODY_DEMO_COLD_PROBE` 因原 blanket EVB 规则拒绝；随后只放开命名冷探针并强化它的依赖和冲突校验。复核发现额外 Console 模式仍可混入，最终明确仅 UART2 Console 和 WDG4000（头文件值与配置一致），不得启用 Shell、Flash/NVM 等无关功能。未绕过正常工程入口，也未修改 SDK/reg。

## 3. 独立目标构建与资源

编译器 ARMClang V6.24 / Keil UV4，实际工程入口 `prj.py cfg → cfgc → prj.py check → make prj → refresh_keil（产品）→ Keil -r`，在独立快照内执行，禁用工程外部 hook。五个真实目标均全量重新编译，0 错误、0 警告。**3 个原默认产品**的 HEX 与 A1 验收版逐字节相同；原 A1 受管预设因通用责任和身份处理增量，HEX 不相同，Host 已独立重验其行为。

| 预设 | 实际编译单元 | Code / RO / RW / ZI (B) | 与 A1 同预设比较 |
|---|---:|---|---|
| cvm0146 | 118/118 | 225668 / 13552 / 2624 / 23116 | 资源与 HEX 相同 |
| turn_lamp | 81/81 | 89472 / 2552 / 480 / 9548 | 资源与 HEX 相同 |
| evb_body_demo | 84/84 | 121856 / 3508 / 1080 / 10524 | 资源与 HEX 相同 |
| evb_body_demo_managed（原 A1） | 86/86 | 128940 / 3556 / 1168 / 10544 | +136 Code，其余不变 |
| evb_body_demo_cold_probe（新增 A2） | 88/88 | 148688 / 4912 / 1180 / 11100 | 探针测量，不代表无 Console 的量产资源 |

原 A1 受管目标 Code 增量来自 `board_cfg.o`（+62 B）与 `can_sm.o`（+74 B）。原 A1 受管 HEX 变更为 `08da7c1becbdcab1a8cc5f7cac1ca29e5f627e9b81525a9a8079da029cf09689`；不会以原 A1 二进制相同作为验收理由。

最终配置校验器最后一次修改后未重编译未变的 C，而在另一独立快照完整重新执行五个预设的配置、项目生成与实际检查。五个结果均与实际编译时的 `.config`、`config.h`、Keil 项目 XML 全字节相同，且各 88/86/118/81/84 个选中 C/ASM 源文件 SHA 逐一相同；最终版本与已编译版本之间工程脚本 AST 只有 `check_config` 改动，所有生产 C、头和预设未变。因此是最终输入等价验证，不是再次全量编译最终校验器的声明。A1 受管之前的字节相等比较器如实失败且记录差异，按上述资源增量和 Host 判据验收。

### 3.1 Probe 固件身份

| 项 | 证据 |
|---|---|
| 配置 | `configs/evb_body_demo_cold_probe.config`；UART2-only Console 115200；WDG4000；无 Shell、Flash/NVM/FEE 特性开关。 |
| 目标 HEX SHA-256 | `9d146b89d05eca6ef22fa247775bff08a2d71b3bcdbcc08b993676fc03c20cea` |
| MAP SHA-256 | `36f51482e915f0f276618217dbca31b81bc96de57b114a6a662e6c9dacc286df` |
| Intel HEX | 每条记录 checksum、EOF 和地址均校验；153732 B 连续已定义字节 `0x00000000–0x00025883`。 |
| 介质边界 | 仅 PFlash 的 76 个 2 KiB 扇区（0–75），覆盖范围 `0x00000000–0x00025FFF`；不含 DFlash、EEPROM。此为镜像范围解析，**不是已擦写的现场记录**。 |
| 内容 SHA-256（按地址排列定义字节） | `e44d2d766e8d3d8c2ea641b5caba5aec2c9c03f169f54c6ed8fa63bc90a0c41f` |
| 控制台 | HEX 含 A2 reset_sources、stage/result/pad/status/generation、phase/reason/gate/epoch/valid/status_known 的实际格式串；尚非采集的串口证据。 |

构建与 MAP 检查均无 libatomic/编译器 GNU 原子辅助符号。SDK Flash 驱动作为原厂编译集合存在，MAP 仅保留与原 A1 相同的 FlashDrv_Init 和 FlashDrv_GetEeeEn，无写/擦操作链接；未引入 UFM Flash/FEE/NVM。SDK/reg 的 142 文件、原始 build 的 262 文件均按文件集合及 SHA 初末一致。没有改默认 config.h、原生产品工程或实际构建目录。

### 3.2 普通三目标 HEX（与 A1 完全一致）

| 产品 | SHA-256 |
|---|---|
| CVM0146 | `6840604a06ea4196e12432f1e6b5dd3e01b17c0986d71f08960acc112002f7a9` |
| TurnLamp | `edc64977f942e48567cb188658b441711acd7c42e473b63c60091baf8e8c4ee5` |
| EVB Body Demo | `bae932c19d401644b249cf5a0c4dc0d5e73d89a4495722466083b0bad82ad678` |

## 4. 已复审的输入与证据身份

下面 SHA-256 为本轮正式生产与测试工作区实读值，并非声称已经提交 Git。设计/评审文档独立于实际编译输入。

| 文件 | SHA-256 |
|---|---|
| src/include/ulp/can_sm.h | `78d93a4d462661ca1da55385aba66ed35c5928b6f300a0caf666acda2c753601` |
| src/mid/can_sm/can_sm.c | `3d9aca1600c30399aaaedf25c6c3af4adc79b4fe849bbe5fc56c35741cc7163b` |
| src/tasks/Kconfig | `a4646f06c091d9eee8b42cf83a3a5bef3456e9cc675ef89b1be1f53c167703f0` |
| configs/evb_body_demo_cold_probe.config | `ef2640d20858a8ff28ccb9f944ff398c1efb2c4f46e9239cb9dc9ed8eab754fe` |
| src/boards/cvm0146_evb/board_cfg.c | `cd490e2152bb41112157785a4242665d3ee0ef16a66e57251494938da016ddba` |
| project/evb_body_demo/comm.c | `bab1879ddf844fa3112cb9a179a00ed2fc501301c6290e4712cb4a0b10551fc5` |
| scripts/prj.py | `5fdfde43fe5f4b81565c84a900c81734ac2a1fa756d3fd7d7fd3db210e403b2e` |
| project/evb_body_demo/tests/run_host.py | `03d9ea0520d1f9a700851099fb6a1854e2fd641320b6a6b8c92a88cfa4e843f6` |
| project/evb_body_demo/tests/test_cold_probe.c | `8c41066068fbae50072e4692fa64df26f2b40648fddf59700fce8b1cb20976da` |
| project/evb_body_demo/tests/test_managed.c | `0330785766484dc9f8144b0d35b2caf3e3ce6be0fb606442fd851a88225cfc11` |
| scripts/tests/evb_managed_board.c | `6bdc6111db410eaed083a5dd52c17de7b79d20f1fc8ace29796d229c3fa51662` |
| scripts/tests/test_build.py | `514a63e6a978ce9608388890d08067a0687b43c0953dbae09d5af5c745d04e94` |
| scripts/tests/test_evb_managed_board.py | `0a419360f6d50e88acdea62e0333eb40abb5f52d504477be256f7a0fdb939896` |

本地证据（仓库根目录相对路径，原始日志/输出不进入正式 Git 交付；此处只保留脱敏索引和摘要）：

| 内容 | 文件 | SHA-256 |
|---|---|---|
| 板级模型日志 | 本地隔离验收证据（未公开） | `a70f87432285bc24942e50556844ed07c2294b33355e2a5812ca079904d5f060` |
| A2 集成结果 | 本地隔离验收证据（未公开） | `6ec5c44f3715cf2e93bd7820aa69eaffdec61fd3f8cba7f095cb9b29a9219892` |
| 45 项全量 Host | 本地隔离验收证据（未公开） | `a32262d36ef4ac18c1d3de45baa01998ac93eb6b6da8b300357358d200b93470` |
| 目标构建输入清单（实际编译时） | 本地隔离验收证据（未公开） | `621863ade3a153c00e8a5a7998633a9dbec865de32fad727e1ab35da970620ad` |
| 最终校验器输入清单 | 本地隔离验收证据（未公开） | `868b63c695102dda7ff0f0f595ffadaac32bc78586c8f913ea4ce9cd6262183e` |
| 五目标资源及 HEX 对照 | 本地隔离验收证据（未公开） | `3b8cc0db189f7665ee7855db987cf35f8e3fc3f313454c45d08a476b757f9cfa` |

逐预设最终校验器等价证据在 本地隔离验收证据（未公开），编译日志、项目、配置、实际 HEX/MAP 在 本地隔离验收证据（未公开）。目录键为 `a2_on`、`a1_on`、`cvm0146`、`turn_lamp`、`evb_body_demo`。

## 5. 实板验收计划（初版软件验收时点）

**原计划结论：PENDING（首轮台架操作前）。** 当时台架串口映射和调试工具占用待确认，尚无实板冷启、抓包、烧录、读回或故障注入结果。实际采集补入以下各节。现场原始设备标识、日志和授权细节不纳入公开文档。后续在独立 EVB、确认设备归属与台架空闲后，按批准的受限镜像范围验证：

- 实时采集真实 reset_sources、两路 prepare/enable/最终 phase/gate/epoch/status/generation；区分软件状态与 physical 状态。
- 常规 ACK 下验证两路业务链、fresh 授权以及实际周期帧；对于旧 TX 硬件责任未知的情形保留未知，不由 CanIf gate 推断总线结果。
- 真实停机、低功耗/唤醒、OLD_ISOLATED 与自动恢复不属本轮已交付能力；如另行验证需建立明确控制器/时钟/邮箱证据边界。

通过的软件输入与构建只可进入单独受控的实板预检，不代表板测 PASS。CanNm 后续可依赖已证实的受管软件接口，不依赖尚未证明的物理睡眠或恢复。


## 6. 首轮实板：已烧录并读回，启动现象不可判定

独立 CVM0146 EVB，使用第 3.1 节镜像；现场确认串口，双路 CAN 观察。用户确认台架空闲并实施断电复电。原始证据保存在本地 本地隔离验收证据（未公开），此处不记录设备序号。

| 项 | 实际证据 |
|---|---|
| 原始镜像 SHA-256 | `9d146b89d05eca6ef22fa247775bff08a2d71b3bcdbcc08b993676fc03c20cea`；153732 B 已定义字节。 |
| 读回保护 | 先备份 155648 B（76 个 2 KiB 扇区，PFlash 0–0x25FFF）；备份 SHA `5a526bebcd79b7b40d7d005af00a96c95894961497d397688440affd918ccfcf`。未定义尾部 1916 B 使用本次备份实际值，含 1846 个非 FF 字节，非填充擦除。 |
| 实际装载/回读 | 合并 HEX SHA `22d7f0d122afa54febc0faf2b6130ba1fcd86d42157c5174650995eeeddcaad3`；一次原生 J-Link 装载 Bank 0，完整 155648 B 回读与合并数据逐字相等，包括原尾部；数据 SHA `1ee4b7b596e73e1f2cd35e4d6b4d0691545cfe2410e30c99a65d27240afee6ae`。FSTAT 备份/装载/读回观测均为 0x00101280。 |
| 边界 | 无 mass erase，无显式 DFlash/EEPROM 操作；范围外未作验证。J-Link VTref 离散读数不能证明 MCU VDD 断电瞬态。下载/读回时原厂连接及 reset/halt/run 不是 POR。 |
| 真实观察 | 300 s，串口 原始 UART 0 B；CAN0、CAN1 各 301 次总线统计，数据帧/远程帧、错误帧、负载、overrun 均为 0。无 phase/epoch 或 reset_sources 日志。采集结论 INDETERMINATE，不能据此推断正常冷启、CanSM 状态或物理 stop。 |

ForceAttach 调试诊断虽接受相应官方选项，实际 DLL 连接仍初始化工作 SRAM、reset/halt MCU 并写入 DWT；未执行后续寄存器读取，首轮异常现场未保全。不从此次连接推导原运行 PC、原复位原因或异常定位。

本地脱敏证据索引：`image-proof.json`、`flash-evidence.json`、`capture-results.json`、`attach-once.log`。首轮 `capture.jsonl` SHA-256 `5120124ed3bdbb19a3e4b080f63f9af53f56a0130b31eb46a6e540c48da7365d`；UART 文件为空。

## 7. 冷探针 stdout 重定向：静态红绿验证及重新构建

首轮镜像确有可独立复现的 C 库配置缺陷。对与实板已读回定义字节一致的原始 AXF/MAP 实际反汇编和调用链核查：原镜像含 9 条 BKPT #0xAB 指令，初始化路径 _initio → freopen → _sys_open，printf 路径含 _sys_write，均涉及 semihost 而非板端 UART 输出。此缺陷有真实机器码证据；由于首轮现场在后续连接时未保全，尚不能认定它是零输出的唯一根因。

修正只启用项目现有选项 `CONFIG_IAR_REDIRECT=y`，在 UV5 构建时使用原有 `src/lib/uv5/redirect.c`（__use_no_semihosting，fputc → console_putchar）。未修改该 C 文件、SDK/reg 或 CAN driver。冷探针配置校验增加该选项为必需项；旧非探针配置不改。

| 本轮三项变化（最终 SHA-256） | 修改范围 |
|---|---|
| configs/evb_body_demo_cold_probe.config — `0a523e8ea6bdc36be0bcda39fc70be6f6f137a940c8ccddb29578404c08a2461` | 新增单一现有重定向开关。 |
| scripts/prj.py — `0ebf3f1d532577c89e2a6c7cce60ce3471d2dc354a4fbef4cadd3293d6150e59` | 仅 probe-only 检查增加该项。 |
| scripts/tests/test_build.py — `7aa6d89ce224cf75bb183c59d563f99445ac88987ed83c09c8ee2ad2d74e562b` | 增加缺重定向时的实际 CLI 负例。 |

最终两独立复核检查三个差分及其余五项生产、五项测试输入 SHA 保持第 4 节原值。

| 本轮复验 | 实际结果 |
|---|---|
| 独立 CLI | 29/29 通过。 |
| 基础 Host | 45/45 通过。 |
| A2 集成 / 原 A1 / 原 Demo | 30/30、42/42、52/52；wire golden 未变。 |
| 新探针独立目标全量编译 | 89/89，0 错误/0 警告；Code/RO/RW/ZI = 146824 / 4900 / 1168 / 10932 B，仅为本次探针测量。 |
| 新探针 HEX SHA-256 | `3cf0a519b4ad8721bf08304ee8862d7e1fec50121a46c388eadaa0f73b9b2a14` |
| 新探针 MAP SHA-256 | `f37fda260cbe51e56cecc05fd2fc3ab1dd3e096330db8afaa4804f46d904aef6` |
| 反汇编/链接 | semihost BKPT 9→0；原 _sys_open、_sys_write、_initio 相关分支不再出现，实际 fputc 调用 console_putchar。 |
| 其余四预设 | 实际完整重新生成配置、头和工程，选择的 source、冻结头/链接输入逐项相同；资源和 HEX 沿用第 3 节已经实际编译的基线，**不是本次重新全编译四个目标**。 |
| 边界 | 142 个 SDK/reg 文件、262 个原 build 文件保持一致。历史 DBC 6 项既有失败未因本次变更宣称修复。 |

本地构建证据目录 本地隔离验收证据（未公开）：

| 文件 | SHA-256 |
|---|---|
| retarget-red-green.json | `5afaa53e1b40d1f7d08b0e648d3952e5477c8f3f6d3a1fa301c16023339bace8` |
| equivalence-summary.json | `c366b5907150491a61da679eda57154813cf6f508e488d69c8f71cbe059150dc` |

Host 证据目录 本地隔离验收证据（未公开）：

| 文件 | SHA-256 |
|---|---|
| cli.json | `a010d0f29024b92e23b2b5eb969e303f27a0a5543aadc99186089f21550bc459` |
| scripts-host.log | `d519724be5d0be15866ba6dc055c950089b96ff0c9bb6e991fa57e261cf15aac` |
| cold-probe-console.log | `ab1b7965f4f620f66f52396d12af677b8b9a20e4426ea195aace4c26fab1ef13` |
| managed-console.log | `9ac480aea99ff79717b1a466b45446b2db71f748d88555a4749704476ad24000` |
| legacy-console.log | `925252b6956ab5e1d1831b940d97679f057f5fbf08e466dc1b9f61e62a4f9b1e` |
| wire-console.log | `478ad9376996b17b9a27d7e2f0c42611b03f48e0c483b96575a8f5a1e9fb4c7d` |

## 8. 第二轮实板：UART 恢复，未获 POR 资格时实际保持 fail-closed

同一独立 EVB，使用第 7 节新镜像。用户确认再次断电复电，且 JP2 选择外部 DC LDO。无 MCU VDD 下降波形或实测最低电压证据，因此不将用户操作等同于已经证实的 POR。

| 项 | 实际证据 |
|---|---|
| 写入及保存尾部 | 新目标定义 151856 B。备份本次涉及 75 个 2 KiB 扇区（0–74，PFlash 0–0x257FF，153600 B），备份 SHA `5ee733a95ffe30d10dace4505f98267a80c2c011c70e8ed622a6fe4282a886b1`，与首轮回读同范围前缀一致。保留本次原尾 1744 B（其中 1729 非 FF）。 |
| 实际装载/读回 | 合并 HEX SHA `50aade7bcbbe647243293cd89ccb6d91d84532bec4cf42c11c6aabbb7b913b63`；一次原生装载 Bank 0，153600 B 完整回读等于合并数据，SHA `8dc72cf1494c278cc9beb756c8369984c1a7a8744a03c1cf156b041b0b98138a`；尾 1744 B 逐字一致。FSTAT 初末观测均为 0x00101280；无 mass erase、无显式 sector75/DFlash/EEPROM 操作，范围外未读回验证。 |
| 串口 | 串口，300 s 实际捕获 330 B；六条 UART 日志留存本地；如下为结论摘要。 |
| CAN0/CAN1 | 各 301 次约 1 s 总线统计；标准/扩展数据帧、远程帧、错误帧、负载、overrun 均为 0。测试未发起正常业务流量刺激。 |
| 本轮结论 | FAIL_CLOSED_OBSERVED；POR_QUALIFICATION_NOT_GRANTED；NORMAL_COMM_NOT_TESTED。UART 修正实板可读；未获准冷启保持 CLOSED 已观察。 |

实际串口诊断结果摘要：两路均报告最近复位 FLS_INITIAL|PIN（0x0808）、prepare UNPROVEN；两路 gate CLOSED、epoch invalid、status unknown。原始串口日志保留在本地，不随公开文档发布。

0x00000808 对应最近复位 FLS_INITIAL|PIN，没有 POR 资格。prepare result=3 为 UNPROVEN，两路 FAULT_UNKNOWN、reason=UNPROVEN、gate=CLOSED、epoch invalid，与设计一致。pad=-1、status=unknown/status_known=0 表明此次未进入真实收发器与控制器读回；state=0 不是 ERROR_ACTIVE 实测。软件拒绝及总线零统计不能证明物理停机、邮箱隔离或正常通信。

证据目录 本地隔离验收证据（未公开）：

| 文件 | SHA-256 |
|---|---|
| image-proof.json | `b3aa8cba9729183c22d1e56278b0c66976060b64505b131d7eda12f7af9615aa` |
| flash-evidence.json | 本地实际备份、装载、读回摘要 |
| capture-results.json | `d65f64d87ea3672f6c503c3a4d33299f01931237a7347d7ad95edd3078434d66` |
| capture.jsonl | `3bf4e18ed253a81e55b357b7f1c72d7ad91fbadcf3da83768576c3d8b20c46fc` |
| uart.bin | `4e0fe913568615f68ef5e55f8aae6b59f193f119b94e57e8e3ee59893877d0d5` |

### 8.1 后续资格核查

官方开发板快速入门 V2.0 pp17–18 说明双供电来源和选择跳线；p20 调试口电源端是 VCC_BRD。拔电动作或 J-Link VTref 不能证明 MCU VDD 低于 POR 阈值。USB/外接调试/通信接口反供、实际 POR 后被 PIN 复位覆盖都是待核查假设，未判定为本次实际原因。RM V2.5 pp247–251 区分最近 RST_FLAG 与历史 RST_SFLAG：POR 位可在后续其他复位时清零；Flash 初始化位在 PIN 复位时可保留。当前组合既不能证明本次未曾 POR，也不能证明当前 CAN 冷启资格。

后续优先在启动早期建立最新完整位掩码与历史位掩码的独立只读快照；诊断主因优先级用于可读上报，不代替组合资格，也不因历史 POR 位放行。无需搬运参考模块，不自动清 sticky、不扩白名单、不改 SDK/reg。按已确认的原有供电方式及厂方资料，由现场人员安全断电后隔离外部可能供电/驱动路径，不改变电路，在具备测量条件时确认 MCU VDD 实际降至近 0 V，再单一正常上电并保证采集不引入额外复位（数据手册 V2.2 p12 的 VPOR 设计范围 1.3–2.1 V）。未建立足够测量及独立启动证据时，保留待验，不重复盲试。

**当前签收范围：** A2a/A2b 软件和独立目标通过；真实 UART 修正及未获资格时 fail-closed 已观察。正常 POR→AVAILABLE/FULL、TJA STB 实板读回、双路正向 CAN、物理 STOP/OLD_ISOLATED、自动恢复/真实唤醒仍未放行。B 阶段不继承上述未证明物理资格。

## 9. 洁净公开候选 A2 软件与目标复验

现场实测旧 retarget 镜像与本次洁净公开候选区分。洁净 cold probe 实际 89 个编译单元、0 error/0 warning，Code/RO/RW/ZI 为 146824/4828/1168/10932 B；HEX SHA-256 为 `504f888bdd125b9f3098cff86012ba1722a1274c7a6c3db63d8ac439a49d1535`，与上文实际板测的旧 retarget 镜像不同。目标反汇编保留 fputc→console_putchar、无 semihost 链接符号和 BKPT。该候选的 actual Host/目标/配置及输入范围见 [S0–S2 洁净公开候选复验](../平台收缩验收/S0-S2-CVM0146单平台验收.md#7-洁净公开候选复验)。

本次洁净目标未烧录，未新增 UART、0x0808 fail-closed、真实 POR/FULL、物理停止、旧责任隔离及恢复的板测证据。原历史观察仍属于其原实测镜像；CanNm B 不从此获得新的物理资格。

