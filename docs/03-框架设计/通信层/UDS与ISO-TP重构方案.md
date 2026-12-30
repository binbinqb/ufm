# UFM UDS 与 ISO-TP 重构方案

**V0.3 · 2026-12-30 · 当前实现与演进边界**

适用基线：仅 `project/app` 与 `project/bootloader` 两个 CVM0146 / AC6 工程。本版依据现行 v4 独立 BSP、共享 UDS/ISO-TP 实现校订 V0.2；已经完成的重构不再重复实施。v4 已完成 Host、目标构建、配套镜像离线核对，以及 **1/1 次独立台架完整升级**（旧 U6 APP 发起，新 v4 Boot 编程，新 v4 APP 启动）。新 APP 自身发起升级和定向时限/异常场景尚未验证；按真实缺陷决定后续修改。

关联：[ISO-TP 设计](ISO-TP设计.md)、[UDS 配置与业务角色设计](UDS共用核心与角色配置设计.md)、[APP 与 Bootloader 共享 UDS 集成设计](APP与Bootloader完整UDS集成设计.md)、[U6 共享 UDS 验收](../../07-评审与验证/U6-Boot共享UDS验收.md)、[BSP 分离设计与验收](../../07-评审与验证/BSP-APP-Bootloader分离设计与验收.md)。

## 1. 定位与边界

### 1.1 设计原则

- 一套共享 ISO-TP + UDS 源码；APP、Boot 各自绑定静态服务表、DID、产品回调及板级资源。
- UDS 负责协议分发、可选单作业生命周期和响应计时；ISO-TP 负责帧传输；升级事务由 Boot 唯一 owner 持有。
- 固件接受报文、控制器真正发送、介质可靠写入是三个不同的完成点。
- 已验证的升级事务、Flash/RAM 执行边界与编程粒度不因协议层调整而改变。
- 保持 Keil 工程与 PRJ 生成器组织，只按真实产品需要增加功能；不引入 PduR、通用设备管理、作业队列或 RTOS。
- SDK/reg 维持原厂版本。任何修改需事先单独评审与批准。

### 1.2 模块职责

```mermaid
flowchart TD
    PC[PC 上位机 / 实板验证脚本] <-->|Classic CAN| CAN[各工程 board_can]
    CAN <--> TP["共享 ISO-TP"]
    TP <--> UDS["共享 UDS 核心 + typed 服务"]
    UDS <--> A["APP diag：身份、升级交接"]
    UDS <--> B["Boot diag：维护与作业"]
    A --> H["共享 handoff / 版本记录"]
    B --> O["boot_protocol：唯一升级事务"]
    O --> I["boot_image：镜像校验与提交"]
    O --> T["boot_target：Flash/RAM/ECC 边界"]
    I --> T
```

| 位置 | 职责 |
|---|---|
| `src/mid/isotp/isotp.c`、`isotp.h` | 分段、组装、流控、接收/发送时限与状态查询 |
| `src/mid/uds/stack/uds.c`、`uds.h` | SID 分发、长度与会话许可、P2/P2*、可选单作业 |
| `src/mid/uds/user/uds_service*.c` | 具名 SID 解析与响应编码；未注册服务不会启用 |
| `project/app/app/diag/app_diag.c` | APP 静态服务表：10、22；身份和版本、编程交接 |
| `project/bootloader/bootloader/diag/boot_diag.c` | Boot 静态服务表：10、11、22、34、36、37；作业调度、许可和 TX0 完成确认 |
| `project/bootloader/bootloader/upgrade/` | 唯一升级事务：地址、长度、序号、校验、元数据提交 |
| `project/app/board/`、`project/bootloader/board/` | 各自拥有 board_can、board_bsp；Boot 的 boot_target 负责介质操作 |
| `src/mid/boot/` | 两工程共享 handoff、版本记录与镜像布局契约 |
| `tools/prj/build/` | 角色构建门禁、配套镜像与生成产物校验 |
| `tools/can_bootloader/` | 产品配置、文件预检、升级协议、模拟 ECU 与异步日志 |

角色独立不是协议复制：APP 不链接编擦入口；Boot 编程入口只有一个 owner。当前工程不依赖旧 EVB 公共 board/diag 适配。

### 1.3 不在本轮范围

生产鉴权（0x27）、0x31 例程、0x3E 会话保活、其他诊断服务、A/B 双镜像、Boot 自更新及独立下载执行的 Flash Driver 均暂缓。GUI 的真实刷写放行需单独完成；不以真实台架验证脚本已能升级来宣称 GUI 已开放真实刷写。

## 2. 一条升级流程走查

现行 v4 配套：Classic CAN 500 kbit/s，物理请求 0x7E0 / 响应 0x7E8；APP 逻辑镜像 40800 B（0x9F60），CRC32 `72A7DDED`；Boot 镜像 46392 B。以下为现行代码及产物的走查；已实测新 Boot 编程至新 APP 正常启动，但本轮入口由旧 U6 APP 发起，新 APP 自身发起仍待验证。

| 步骤 | 数据与行为 |
|---|---|
| 1 | APP 正常启动，恢复 Cache 与 PFlash 预取；初始化自己板级 CAN 和 UDS。 |
| 2 | PC 发送 `10 02`，APP 判定编程交接许可，保留单作业；前台的同一轮 Uds_Run 可执行首次 step。 |
| 3 | APP 提交 `7F 10 78`，板级查询 TX0 真正完成。 |
| 4 | 仅完成确认成功后写 REQUEST 交接标记并复位；不允许以软件接受替代完成确认。 |
| 5 | Boot 依据复位原因消费一次有效交接标记，进入维护入口；关闭 Cache 与 PFlash 预取。 |
| 6 | Boot 提交 `50 02 00 32 01 F4` 成功后打开接收入口与 READY 流程。这里是软件接受，不是单独的 TX0 硬件完成确认。 |
| 7 | `34 00 44 00 01 00 00 00 00 9F 60` 请求目标地址 0x10000、逻辑长度 40800 B；`7F 34 78` 实际完成后才允许擦除操作。先失效/擦除原元数据并判空，再擦除 APP 区；成功才发 74。 |
| 8 | 36 每块先 `7F 36 78` 并确认，按 256 B Section 颗粒写入和回读比较，再发 76。共 160 块；最后 96 B 逻辑数据加 160 B FF（仅实际载荷计算 CRC）。 |
| 9 | 37 携带 CRC32，先确认 78，再分段重读/校验逻辑图像；写入并回读验证元数据，成功才发 77。 |
| 10 | 仅 DONE、镜像有效且持有维护许可时，接受 `11 01`。提交 `51 01` 后确认 TX0 实际发送，再复位。 |
| 11 | Boot 冷启验证镜像并跳 APP；APP 恢复 Cache 与预取，F189 读取角色身份，F1B0~F1B3 读取版本/构建标识。 |

```mermaid
sequenceDiagram
    participant P as PC
    participant A as APP
    participant B as Boot
    participant F as Flash
    P->>A: 10 02
    A-->>P: 7F 10 78
    Note over A: TX0 完成后写 REQUEST 并复位
    B-->>P: 50 02 00 32 01 F4
    P->>B: 34 00 44 + 地址 + 长度
    B-->>P: 7F 34 78
    B->>F: 确认后元数据失效、判空、擦 APP
    B-->>P: 74
    loop 每个 256B Section
        P->>B: 36 + 序号 + 数据
        B-->>P: 7F 36 78
        B->>F: 确认后写入 / 回读
        B-->>P: 76
    end
    P->>B: 37 + CRC
    B-->>P: 7F 37 78
    B->>F: 确认后 CRC 校验 / 元数据提交
    B-->>P: 77
    P->>B: 11 01
    B-->>P: 51 01
    Note over B: TX0 完成后复位，冷启验证镜像
    P->>A: 22 F189 / 版本 DID
    A-->>P: 62 + DID 数据
```

当前 34/36/37 为本项目的编程事务合同，不是承诺任意标准 UDS 客户端或任意刷写算法均可互操作。只允许匹配的 SREC 产物和升级流程。

## 3. 状态机

### 3.1 UDS 可选单作业

```mermaid
flowchart TD
    Idle[空闲] -->|服务 admit + JobBegin| Run[作业执行 step]
    Run -->|WAIT| Run
    Run -->|应答就绪且有效| Send[ISO-TP 提交]
    Send -->|BUSY 且未超时| Send
    Send -->|接受 78 且产品确认成功| Pending[等待后续应答]
    Pending --> Run
    Send -->|接受终态且产品确认成功| Done[释放作业]
    Done --> Idle
    Run -->|失败 / 超时 / 撤销| Cancel[取消：关闭事务资格]
    Pending -->|失败 / 超时 / 撤销| Cancel
    Send -->|错误 / 确认失败| Cancel
    Cancel --> Idle
```

`Uds_JobBegin` 保留请求，同轮 `Uds_Run` 即可推进作业；期间原始 RX 由产品按忙期契约丢弃，不再交给 ISO-TP 发额外 FC；作业结束前清除旧 RX。取消不代表已经写入的介质回滚。

### 3.2 角色与升级事务

```mermaid
flowchart TD
    A[APP 正常] -->|10 02 + 78 实际确认| R[写 REQUEST / 复位]
    R --> B[Boot 消费有效交接标记]
    B -->|50 02 提交成功| Ready[READY]
    Ready -->|34 + 78 实际确认| Erase[擦除]
    Erase -->|成功| Dl[DOWNLOAD]
    Dl -->|36 + 78 实际确认| Write[写入并回读]
    Write --> Dl
    Dl -->|37 + 78 实际确认| Verify[校验与提交]
    Verify -->|成功| Done[DONE]
    Done -->|11 01 + 51 实际确认| Reset[复位]
    Reset --> Check[Boot 冷启校验]
    Check -->|镜像有效| A
    Check -->|镜像无效| Maint[留在 Boot 维护入口]
    Erase -->|失败| Maint
    Write -->|失败| Maint
    Verify -->|失败| Maint
```

交接标记固定于 SRAM 保留区 `Image$$BOOT_HANDOFF$$Base`（0x1FFF03F8），用 tag 和反码验证。写入顺序先清 tag、后写反码、最后写 tag，配合 DSB 与系统复位。只有满足复位原因和初始化条件才读取，不能将无效 SRAM 内容当成授权。维护事实来自交接或当前试验板条件，它不是产品身份认证，也不是安全凭据。

Boot 的业务状态与 UDS 核心会话字段不是同一状态机。当前 Boot 保持核心 DEFAULT 会话，角色自行维持编程事务；S3=5000 ms 的配置不意味着在 Boot 中已有编程会话 S3 自动退出。APP 的 10 02 是进入升级路径的请求，不授予无限制写权限。

## 4. 接口与资源

### 4.1 单作业接口

| 接口/数据 | 所有者与契约 |
|---|---|
| `admit` | 产品提供：0 允许，非零为拒绝 NRC；分发前、step 前、提交前重新检查。 |
| `step` | 产品提供：WAIT 尚无应答；REPLY 产生应答；FAILED 无法完成。 |
| `submitted` | 可选产品钩子；在 ISO-TP 软件接受后同步执行。通用 UDS 可为空；当前 APP/Boot 用它确认 TX0，失败则取消。 |
| `cancel` | 产品提供：撤销旧作业与事务资格，不承诺介质回滚。 |
| `Uds_JobConfig` / `Uds_JobType` | 产品静态分配；运行中的作业状态由核心独占写入。 |
| `Uds_JobResponse.bytes[7]` | 当前作业单帧响应上限；核心检查长度与 SID。非法输出取消作业；不保证生成 NRC。 |
| 请求与传输缓冲 | 被保留的 ISO-TP 数据在作业期间不得覆盖；每镜像只有一个诊断 owner。 |

### 4.2 传输完成与时限

| 项目 | 当前合同 |
|---|---|
| P2 / P2* | 宣告 50 / 5000 ms；核心以 getTimeMs 管理软件提交时限。收到 ISO-TP ACCEPTED 后更新 pending 阶段。 |
| S3 | 配置 5000 ms；核心非默认会话空闲时生效，活动作业走自身时限。当前 Boot DEFAULT 角色不依赖 S3。 |
| 作业总时限 | APP 5050 ms，Boot 120000 ms；按可见软件时钟计算。 |
| N_Cr / N_Bs | 各 100 ms：等待接收连续帧 / 等待对端 FC，各有独立计时。 |
| ISO-TP 接收广告 | BS=1、STmin=1 ms；发送端遵循收到的 FC 参数，不能把全部实际帧间隔等同于 1 ms。 |
| ISO-TP PDU | 当前 Boot 最大接收 258 B；单作业应答 ≤7 B。 |
| TX0 实际确认 | 各 role `board_can_confirm_tx` 最多等待 50 ms；只能据此认定具体提交的控制器发送完成。 |

**待明确/验证的时限边界：**核心在 `IsoTp_Send` 前后检查时限，并在软件接受时续期 P2*，随后调用同步的产品 `submitted`。该钩子最长仍可能等待 50 ms，核心没有在其返回后重新读取期限，而复位副作用可能已在钩子内执行。因此“在软件期限内提交”不等价于“最终上线应答在物理期限内完成”。在实板回归后定向验证此边界；若要求硬时限，必须将完成判据及超时取消放在不可逆动作之前，不能靠复位后再检查。

Flash 操作屏蔽中断时 SysTick 可能延迟，Boot 还按真实步骤数辅以 78 调度；正常路径的实板观察值不是最坏时间上界。上位机记录线程接收时刻也不是 CAN 硬件线上时刻。

### 4.3 板级与介质契约

| 角色 | 要求 |
|---|---|
| APP | 独立 BSP；恢复 Cache 与 PFlash 预取后启用通信；不链接编擦实现。 |
| Boot | 独立 BSP；编程期间 Cache 和 PFlash 预取同时关闭，ECC 检查保持使能；只走真实 SDK Section 写入与 RAM 执行边界。 |

256 B Section 粒度、擦除后判空、写后读回、逻辑长度 CRC、最后提交元数据必须保留。Cache 与预取同时关闭是既有台架验证支持的组合控制条件，不表示已证明某一特性是 ECC 异常的唯一根因。单镜像和单元数据提交不承诺 A/B 回滚或任意断电原子性。

### 4.4 服务绑定与上位机

- APP：10、22；Boot：10、11、22、34、36、37。静态表而非所有 SID 自动启用。未注册服务不进入业务执行，拒绝顺序以当前角色实际合同为准。
- Boot先按许可和业务状态判断，再调用 typed 解析；例如 DOWNLOAD 中畸形36可能先发78，再返回失败。不能以通用长度检查改变既有 NRC 优先顺序而不做回归。
- `tools/prj/build/check_targets.py` 检查共享 typed 服务与目标禁止符号；禁止旧分发器、虚假编程占位服务、Phrase 编程进入正式目标。
- APP SREC 与 Boot 产物由 PRJ 编译后脚本校验；配套清单 schema 2 核对共享协议输入和各角色独立 BSP。CRC/哈希用于完整性检查，不代表认证。
- Python GUI 使用产品配置、SREC 预检、模拟 ECU、虚拟 CAN；真实通道当前仅只读查询，实板测试脚本与 GUI 写权限是不同入口。独立 Flash Driver 尚未交付/下载执行。
- 异步日志：16384 条有界队列，每128条或100 ms 刷新；通信线程记录收发时刻，后台写盘；日志异常要显式报告，不能自动把未知 ECU 状态当成失败重刷。

## 5. 失效约束与反例

| 必须守住的边界 | 失守后果 |
|---|---|
| 忙期不得再次处理原始 FF 或旧 RX | 多余 FC/过期请求影响当前事务。 |
| APP 78、Boot 51 确认失败不执行对应复位 | 上位机未得到确定应答，设备却切换角色。 |
| 首个 34/36/37 的 78 真实确认前无介质副作用 | 未获确定响应即可能使旧镜像失效或改变数据。 |
| 先失效原元数据并判空，再擦 APP；完整校验后才提交 | 半成品镜像可能被启动。 |
| Flash/ECC 状态异常时停止当前事务 | 不可靠的数据被标记有效。 |
| 通信错误或未知终态不自动重放编程副作用 | 顺序、CRC、记录提交与主机认知失去一致性；取消不回滚介质。 |
| 保持部件唯一 owner 与输入断档清理 | 重复副作用或旧请求跨作业泄漏。 |
| 未确认完整性、有效性和复位条件时留在维护入口 | 无效镜像跳转或错误维持升级资格。 |

## 6. 证据边界

### 6.1 当前 v4：已经验证

| 类别 | 证据 |
|---|---|
| Host | BSP 分离 33/33；PRJ 回归完成，其中曾有一次 WinError5 后重试。 |
| 目标构建 | APP 40800 B、Boot 46392 B，AC6 双目标均 0 error / 0 warning。 |
| 配套 | schema 2 清单与镜像离线核对通过，共享协议一致，角色 BSP 分别追踪。 |
| 实板升级 | 1/1：旧 U6 APP（CF832B57）发起；JLink 仅安装新 Boot（F9B31ECF），CAN 完整升级 18.2740169 s、160 块、5739 对 FC→CF、11985 帧。FC→CF 软件间隔 min 1.6664 ms / max 4.5881 ms，78→50 为 43.8863 ms。 |

### 6.2 历史证据：不继承为 v4 实板结果

| 路径 | 当时结果 |
|---|---|
| U6 共享 UDS 路径 | 实际一次完整升级成功（1/1）；总耗时 18.4877 s，160块，FC→CF 5760对，Host 观察最大3.9118 ms；有效镜像区域检查通过。 |
| 更早专用分发路径 | 91/91 次完整升级成功后停止，Host 观察峰值90.72 ms；与现共享 UDS/独立 BSP 路径不同。 |

两批证据均不代表当前 v4 的成功率、物理 P2/P2* 硬上限、全片完整性或生产授权。历史镜像长度/CRC 与本版不同，使用相应验收记录追溯。

### 6.3 尚未验证/不在本轮范围

- 新 v4 APP 自身发起升级；更多轮次与异常恢复尚未验证。本次 1/1 只覆盖旧 U6 APP 发起至新 v4 APP 正常运行。
- 定向验证软件接受与物理完成的截止边界、确认失败后无复位/新副作用；未知终态后的恢复流程。
- 实板断电与异常介质恢复、生产鉴权、独立 Flash Driver、长期统计及通用 GUI 真实刷写放行。

## 7. R1-R7 复核结果及最小推进

| 阶段 | 当前判定 | 接下来 |
|---|---|---|
| R1 | **已实现**：角色静态服务表、共享 typed 服务、旧分发门禁。 | 保留现有合同；不重写 SID 分发。 |
| R2 | **已实现**：角色各自配置/回调、板级独立，共享协议。 | 不增加抽象层或新公共配置文件。 |
| R3 | **已实现，需回归**：作业忙期清空原始 RX 及旧传输状态。 | 回归乱序/多余 FF 等边界；非必要不改架构。 |
| R4 | **已实现**：7 B 单作业应答边界及合法性检查。 | 仅在产品需要异步多帧响应时扩展。 |
| R5 | **正常路径通过，边界待验证**：v4 Boot 编程、新 APP 启动 1/1；新 APP 发起及软件/物理时限边界未闭合。 | 先补新 APP 发起，再定向测试必要边界。 |
| R6 | **已实现**：APP/Boot 各自 PRJ 工程、BSP、目标与配套清单。 | 仅清理明确无依赖的遗留物，不重做工程组织。 |
| R7 | **部分实现**：普通冷启校验并跳 APP、角色编程门禁。 | 保持单镜像设计；独立 Flash Driver、真实 GUI 写权限及生产鉴权延期。 |

**下一步顺序：**

1. 已完成旧 U6 APP 发起 → 新 v4 Boot 编程 → 新 v4 APP 启动和有效镜像读回（1/1）。下轮使用现有新 APP 发起，验证 10 02→78→复位→50 02 的新角色交接，并单独记录此次入口来源，不能把旧 APP 发起的结果继承为新 APP 已验证。
2. 使用现有 Host 验证设施和台架做定向时限/完成测试。至少区分 BUSY（尚未提交，可在剩余期限内重试）、ERROR（提交失败，应取消）、软件接受但真实完成失败/超时（结果未知，禁止执行复位或自动重放）。检查临界 P2/P2* 是否错误续期、取消后旧 RX 是否清除及事务资格是否重新建立。
3. 若发现真实缺陷，只修改责任模块的最小必要部分，同步独立审查、构建、必要板测和文档；否则保持现有实现。之后按产品需求逐项决定新增会话、诊断、安全或 GUI 升级功能。

## 附录 A 术语

| 术语 | 定义 |
|---|---|
| 单作业 | 同一角色同一时刻只保留一个业务请求，由前台逐步推进。 |
| 软件接受 | ISO-TP 已接纳一份应答；不是控制器或介质成功。 |
| 完成确认 | 当前对应 TX0 邮箱实际发送完成，经板级接口观察。 |
| 交接标记 | 保留 SRAM 中一次性的 APP→Boot 路径选择标记，不是安全凭据。 |
| 维护事实 | Boot 基于允许的交接或台架入口建立的维护资格。 |
| typed 服务 | 负责协议字段解析和编码的共享服务函数，产品负责业务。 |

## 附录 B 外部参考与取舍

原厂 CVM0146 Bootloader 指南与示例（AN00325、cva_asw_m0146、cva_bootloader_m0146）支持共享协议、APP/Boot 职责划分以及 RAM 执行的 Flash 操作。UFM 保留已验证的 256 B Section 和镜像完整性校验，不照搬原厂事务缓冲颗粒，不以原厂等待逻辑为理由修改 SDK/reg。独立下载的 Flash Driver 属后续交付课题。

## 附录 C 源码导航

| 主题 | 路径（当前 v4） |
|---|---|
| 单作业响应数据与回调契约 | `src/mid/uds/stack/uds.h:200` |
| 作业取消、请求保留、推进及提交 | `src/mid/uds/stack/uds.c:231,280,360,412–455` |
| 活动作业与 S3/同轮调度 | `src/mid/uds/stack/uds.c:538–574` |
| 流控、时限及状态查询 | `src/mid/isotp/isotp.h:62–67`；`src/mid/isotp/isotp.c:655–765,825,925–972` |
| APP 78 实际确认/交接 | `project/app/app/diag/app_diag.c:130–145` |
| APP/Boot TX0 实际完成 | `project/app/board/board_can.c:51–66`；`project/bootloader/board/board_can.c:48–63` |
| 忙期 RX 丢弃 | `project/app/app/main.c:50–61`；`project/bootloader/bootloader/main.c:58–69` |
| Boot 角色服务、50提交、78/51确认、S3边界 | `project/bootloader/bootloader/diag/boot_diag.c:65–83,189–196,242–250,329–348,382–384` |
| 元数据失效/擦除 | `project/bootloader/bootloader/upgrade/boot_protocol.c:127–151` |
| 冷启镜像验证 | `project/bootloader/bootloader/upgrade/boot_image.c:140–171` |
| 介质与运行条件 | `project/bootloader/board/boot_target.c:42–64,193–209,233–263` |
| 角色板级条件 | `project/app/board/board_bsp.c`；`project/bootloader/board/board_bsp.c` |
| 工程门禁与配套 | `tools/prj/build/check_targets.py`；`tools/prj/build/check_pair.py` |
| GUI 写权限及异步日志 | `tools/can_bootloader/boot_protocol.py`；`tools/can_bootloader/async_trace.py` |

