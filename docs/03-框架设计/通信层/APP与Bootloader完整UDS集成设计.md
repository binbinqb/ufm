# UFM APP 与 Bootloader 完整 UDS 集成设计

**V0.2 · U6 实现说明 · 2026-12-30 · binbina**

适用范围：CVM0146，单 APP 槽，独立 EVB、Classic CAN 维护链。本文为当前框架设计主文档，描述已实现的共享 UDS 集成；实物证据单列于第 6 节。V0.1 的双目标和独立 Flash Driver 方案不再是当前交付基线。

## 1. 定位和边界

APP 与 Bootloader 各自是一份独立固件，采用同一个 CAN 驱动、ISO-TP、UDS 核心和按角色选配的公共服务文件。**完整协议栈指完整的分层、统一分发和应答生命周期、按需编译的公共协议实现，不等于启用全部 SID。** 两个映像在不同时刻运行，当前映像只有一个前台传输与请求所有者。

```mermaid
flowchart TB
    PC[维护上位机] <-->|Classic CAN| DRV[CAN0 Driver / 收发器]
    DRV <--> L[EVB 物理链路 evb_link]
    L <--> TP[共享 ISO-TP]
    TP <--> UDS[共享 UDS 核心 / 可选 Job]
    UDS <--> SVC[共享 SID 服务解析及应答编码]
    SVC --> APP[APP 角色 app_diag]
    SVC --> BOOT[Boot 角色 boot_diag]
    APP --> A[身份 DID / 确认后软件复位]
    BOOT --> BUS[唯一镜像事务 boot_protocol]
    BUS --> IMG[镜像边界 / CRC / 提交 boot_image]
    IMG --> HW[板级介质 boot_target]
```

| 层 | 职责 | 不承担 |
|---|---|---|
| CAN / evb_link | 物理帧过滤、TX0 提交与完成、断档观察 | SID 解析 |
| ISO-TP | 分段、组合、流控、传输状态 | 镜像业务 |
| UDS 核心 | 查表分发、一份请求、作业应答、超时和取消 | 产品写权限 |
| 共享服务 | 确定协议长度、字段和响应字节 | Flash 状态或复位 |
| APP 角色 | 身份数据、10 02 准入及确认后交接 | 擦写介质 |
| Boot 角色 | 静态 SID 表、作业调度及实际发送确认 | 第二套镜像状态 |
| Boot 事务 | 地址、长度、偏移、序号、验证、提交 | CAN 或 PDU 解析 |
| 板级介质 | 原厂 Flash 接口、SRAM 执行边界、硬件状态 | 远程权限政策 |

运行模式为裸机前台；正式产品可用自身业务适配与公共 ISO-TP/UDS，当前两例程不引入额外 CanIf 队列、设备管理层或 RTOS。S2 是独立 EVB 恢复入口；系统完整鉴权、真实负载控制、A/B、Boot 自更新、DFlash 校准、独立下载 Flash Driver 不在现阶段交付范围。

## 2. 一次完整走查

以 40952 B 逻辑 APP 镜像、CRC32 B1EBB86B 为例，在独立 EVB CAN0 500 kbit/s，物理请求 0x7E0、响应 0x7E8，Classic CAN 8 B 数据域。代码前台基于 1 ms tick，UDS P2 = 50 ms、P2* = 5000 ms。

```mermaid
sequenceDiagram
    participant H as 上位机
    participant A as APP
    participant B as Boot
    participant F as APP 槽 / 元数据
    H->>A: 22 F1 89
    A-->>H: 62 F1 89 A0 01 00 00
    H->>A: 10 02
    A-->>H: 7F 10 78
    Note over A: TX0实际完成后写交接标记并系统复位
    Note over A,B: Boot消费一次REQUEST，保持维护驻留
    B-->>H: 50 02 00 32 01 F4
    H->>B: 34 00 44 00 01 00 00 00 00 9F F8
    B-->>H: 7F 34 78
    B->>F: 先擦元数据，再逐扇区擦APP
    B-->>H: 74 20 01 02
    loop 160块（159块256B，末块248B）
        H->>B: 36 seq data
        B-->>H: 7F 36 78
        B->>F: 写256B并回读比较
        B-->>H: 76 seq
    end
    H->>B: 37 B1 EB B8 6B
    B-->>H: 7F 37 78
    B->>F: 实际镜像CRC / 向量 / 提交标记
    B-->>H: 77
    H->>B: 11 01
    B-->>H: 51 01
    Note over B: 实际TX0完成后系统复位
    B->>F: 冷启动读标记、长度、向量、全镜像CRC
    Note over B,A: VTOR/MSP/入口交接
    H->>A: 22 F1 89 / F1B0~F1B3逐项查询
    A-->>H: APP身份与实际映像版本
```

1. Boot 冷启动检查元数据、镜像向量与 CRC，通过后写 `AVAILABLE`，交接 APP；APP 恢复 Cache/预取，建立 CAN0 和 UDS，验证本机 Boot 版本记录及交接标记。
2. APP 的 10 02 入口调用共享服务及 `Uds_JobBegin`，作业产生 7F 10 78。提交后同步检查当前 TX0 完成状态，随后由 APP 写入 `REQUEST`、执行 DSB 和系统复位。
3. Boot 识别有效系统复位原因并消费 `REQUEST`，锁存既有维护事实，检查 Flash 可用性及 Cache/预取关闭事实，然后初始化独立的 UDS 实例。`boot_diag_app_handoff` 在 CAN 接收前发出共享编码的 50 02 应答，事务进入 READY。
4. 收到 34 后，解码固定四字节地址、四字节长度。Boot 在首次 78 实际确认后先擦元数据扇区，再逐个擦 APP 扇区，全部完成返回 74 20 01 02；最大传输 PDU 为 258 B。
5. 每个 36 首先确认 78，再使用保留请求内的数据视图。每次实际写入 256 B Section 并回读；末块 248 B 数据，补齐 8 B FF，逻辑 CRC 只覆盖 248 B。成功返回 76 和原序号，序号按 8 bit 回卷。
6. 37 携带四字节大端 CRC。确认 78 后，从介质每次读取最多 256 B 进行完整校验，确认向量后才写元数据并回读。介质提交完成后返回 77。
7. 11 01 在 DONE、有效镜像和维护资格下返回 51 01。确认这帧实际发送后复位，Boot 再次完成启动资格核验，APP 通过 F189/F1B0~F1B3（逐 DID）返回身份与版本信息。

## 3. 三个状态机

### 3.1 启动与映像交接

```mermaid
flowchart TD
    R[Boot Reset / 初始化 ECC RAM 和时钟] --> H{有效 APP REQUEST?}
    H -->|是| M[维护入口：消费REQUEST]
    H -->|否| S{S2救援有效?}
    S -->|是| M
    S -->|否| Q{Flash健康且镜像通过完整核验?}
    Q -->|否| RO[维护驻留 / 未授权只读]
    Q -->|是| J[设置AVAILABLE / VTOR MSP / 跳APP]
    J --> A[APP恢复Cache和预取并校验Boot记录]
    A --> P{10 02且资格成立?}
    P -->|否| A
    P -->|是| Tx{78实际TX确认?}
    Tx -->|失败| A
    Tx -->|成功| REQ[写REQUEST / DSB / 软件复位]
    REQ --> R
    M --> HW{介质和缓存准入通过?}
    HW -->|否| RO
    HW -->|是| W[维护事务待命]
    W --> End[提交成功且51实际TX确认]
    End --> R
```

`AVAILABLE`/`REQUEST` 是 SRAM 保留区的 tag 与反码，按复位原因、标记及镜像事实共同校验。上电 POR 优先，旧标记不成为新请求；Boot 消费后清零；APP 初始化读取一次后清零。它只表示当前独立 EVB 的交接资格，不是量产密钥、身份凭据或 DFlash 参数。

S2 启动时锁存救援事实，用于受损 APP 可能触发 CPU 异常时留在 Boot；无 S2 的普通冷启动先检查镜像，真实同步 ECC 故障可能先发生异常。故障后不能宣称自动恢复、始终保有通信或可回滚原 APP。

### 3.2 公共 UDS 作业，单请求所有权

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Job: Uds_JobBegin成功
    Job --> Step: 时限/资格通过
    Step --> Job: WAIT
    Step --> RetainedSF: REPLY
    RetainedSF --> RetainedSF: 确定未受理BUSY / 有界重试
    RetainedSF --> Confirm: 受理OK
    Confirm --> Job: 78且产品确认
    Confirm --> Idle: 终态且产品确认
    Job --> Cancel: 截止/撤权/断链
    Step --> Cancel: 失败或截止
    RetainedSF --> Cancel: ERROR/截止/撤权
    Confirm --> Cancel: 确认不可信
    Cancel --> Idle: 释放、丢旧接收、通知产品
```

`Uds_Init` 配置可选 caller-owned `Uds_JobType` 与 `Uds_JobConfig`；原非作业产品保留同步路径。`Uds_Run` 对一份已收到的 PDU 查表分发；公共 `Uds_JobBegin` 在合法前台回调内确定独占，复用既有 `UdsType.payload`。作业活动期间，产品入口先丢未处理硬件 RX，核心清理软件 TP 接收状态，避免竞争 FF 先触发 FC 或覆盖请求。

`step` 每次返回 WAIT、REPLY 或 FAILED。响应最多为七字节 SF PDU；重试只重发已保存响应，确定未受理 BUSY 时不重执介质或产品回调。旧的多帧发送在途时拒绝开始作业。`submitted` 同步回调发生在当前 PDU 被受理后、下一次 RX/Poll/TX 前。协议提交成功与硬件 TX 完成是不同事实；真实确认由产品调用 `evb_link_confirm_tx` 完成。

作业检查初次 P2、78 受理后的 P2*、每次待发应答的 P2 和总时限。服务执行前后、发送前后核对资格与可见时钟；迟到已受理的帧只取消，不续期或再次执行。取消释放软件请求与回复状态，不能召回硬件已经受理的帧或撤销实际写入。

### 3.3 Boot 镜像唯一事务

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> READY: 10 02 / 已批准APP交接
    READY --> ERASE: 合法34
    ERASE --> ERASE: 确认78后每次擦一扇区
    ERASE --> DOWNLOAD: 擦完 / 74
    DOWNLOAD --> DOWNLOAD: 36确认78 / 写回读 / 76
    DOWNLOAD --> VERIFY: 合法37 / 全部块接收
    VERIFY --> VERIFY: 确认78 / 每次核验一段
    VERIFY --> DONE: CRC向量合格 / 提交回读 / 77
    DONE --> [*]: 11 01 / 51确认 / 复位
    ERASE --> FAILED: 失败或撤权
    DOWNLOAD --> FAILED: 失败或撤权
    VERIFY --> FAILED: 失败或撤权
    FAILED --> READY: 尚具维护资格的新10 02
```

状态 `IDLE/READY/ERASE/DOWNLOAD/VERIFY/DONE/FAILED` 的数值依次为 0~6，供 F1A0 读取。`boot_protocol_t` 是唯一镜像事务所有者；`boot_diag` 的 `action` 仅表示当前 UDS job 驱动哪一个 typed 操作，`pending_confirmed` 仅区分应答实际确认和介质推进。U6 保留旧 Boot 无 S3 会话超时的合同，通用 UDS 的 session 在 Boot 保持 DEFAULT，维护资格和镜像状态由事务所有者决定；其他角色仍可按自己的 UDS 会话配置运行。3E 未注册，不能凭本版推断已支持 TesterPresent 保活。

## 4. 接口、数据与文件

### 4.1 公共接口和角色绑定

| 入口/回调 | 所有权和数据合同 |
|---|---|
| `Uds_Init / Uds_Run / Uds_Abort` | 公共核心，一前台上下文；维护传输、分发、取消 |
| `Uds_JobBegin / Uds_JobActive` | 当前 PDU 独占；产品据 active 决定 RX 门控 |
| `Uds_JobConfig.admit` | 产品的重复准入检查，无介质副作用；已受理 job 不能因合法状态推进误拒绝 |
| `Uds_JobConfig.step` | 产品推进一次业务或生成待发 PDU，保留原始数据 |
| `Uds_JobConfig.submitted` | 当前应答受理后确认；false 表示不确定、应撤销上下文 |
| `Uds_JobConfig.cancel` | 产品撤销上下文；持久化实际事实不因取消而回滚 |
| `boot_diag_revoke` | 断链后主动撤销 Boot 维护资格，即使 job 已结束 |
| `evb_link_discard_rx` | 现有 CAN ioctl 清除当前轮询硬件 RX，不代表回滚写或硬件 TX |

公共 typed 服务提供以下具名协议读写功能。角色薄回调调用公共编码器和解析器，再把已解释的字段交给唯一事务；没有另一个 raw-SID switch。

| SID | 公共实现 | 产品回调/事务职责 |
|---|---|---|
| 10 | `UdsService10_ParseProgramming`、`_ProgrammingReply`、`_DeferredProgramming` | APP 78交接；Boot 进入 READY 与 50 应答 |
| 11 | `UdsService11_ParseHardReset`、`_HardResetReply` | DONE/valid/维护判断，51 确认后复位 |
| 22 | `UdsService22_ReadSingleDid`（调用 `_ReadDataByIdentifier`） | 只读 DID，Boot实时准备 F1A0 |
| 34 | `UdsService34_ParseFixedDownload`、`_DownloadReply` | `boot_protocol_download` 检查地址/长度、`poll` 擦除 |
| 36 | `UdsService36_ParseBlock`、`_BlockReply` | `boot_protocol_transfer` 精确剩余长度和序号、实际写回读 |
| 37 | `UdsService37_ParseCrc`、`_ExitReply` | `boot_protocol_finish` 初始化校验、`poll` 验证/提交 |

`ParseBlock` 返回指向原 PDU 的借用视图，只在原请求仍由 job 持有时有效；不复制第二个 256 B 下载数据缓存。`Uds_JobResponse` 为 7 B PDU + 长度。编程帧必须按协议指定顺序确认；刚收到 ERASE 或 VERIFY 请求不代表实际介质已改变。

### 4.2 服务与 DID 矩阵（当前已启用）

| SID | APP | Boot |
|---|---|---|
| 10 | 有合格 Boot record 与 AVAILABLE 才注册；仅物理 02 | 注册；有维护许可才执行 02 |
| 11 | 未注册 | 注册；物理 01 且 DONE/valid/maintenance |
| 14 | 未注册 | 未注册 |
| 19 | 未注册 | 未注册 |
| 22 | 单 DID，只读 | 单 DID，只读 |
| 27 | 未注册 | 未注册 |
| 28 | 未注册 | 未注册 |
| 2E | 未注册 | 未注册 |
| 2F | 未注册 | 未注册 |
| 31 | 未注册 | 未注册 |
| 34 | 未注册 | 受既有维护资格及 READY 限制 |
| 36 | 未注册 | 受既有维护资格及 DOWNLOAD 限制 |
| 37 | 未注册 | 受既有维护资格及 DOWNLOAD 限制 |
| 3E | 未注册 | 未注册 |
| 85 | 未注册 | 未注册 |

其余公共服务源码与旧产品的既有 ABI 保留；不把历史占位服务自动放入 Boot 角色或视为已经实现。APP 非注册 SID 返回 0x11；Boot 有维护许可的未注册 SID 返回 0x11，无许可返回 0x22。物理链路仅收标准物理 ID 7E0；本版两个示例不接收功能寻址。10 82、11 81 的抑制位不是已批准子功能。

| DID | 数据格式 | APP | Boot |
|---|---|---|---|
| F189 | 角色 A0/B0 + 01 00 00 | 可读 | 可读 |
| F1A0 | maintenance, image_valid, state（各1 B） | — | 可读 |
| F1B0 | Boot 软件版本 4 B | 合格记录时可读 | — |
| F1B1 | APP 软件版本 4 B | 合格记录时可读 | — |
| F1B2 | Boot 构建标识 4 B | 合格记录时可读 | — |
| F1B3 | APP 构建标识 4 B | 合格记录时可读 | — |

F189 为协议/角色身份，而不是构建版本；F1A0 valid 为当前已经核验的事实。S2 强制驻留时未做旧 APP 资格校验，valid=0 不代表已经证明镜像损坏。F1B0~F1B3 属 APP 角色，本期 Boot 延续旧编程角色 F189/F1A0 契约。版本来自 48 B 的镜像内固定记录（64 B 保留区），不存在为版本号专门写 DFlash 的流程。

### 4.3 工程组织与唯一文件所有权

```text
src/
  boards/cvm0146_evb/diag/   evb_link.c/.h, evb_diag.c/.h（板级适配/APP单DID绑定）
  mid/isotp/                isotp.c/.h
  mid/uds/stack/            uds.c/.h, stimer.h
  mid/uds/user/             公共 uds_serviceXX.c/.h, uds_elapsed.h
  mid/boot/                 布局、交接、版本记录契约
project/
  app/
    src/main.c              APP启动、调度、复位
    src/diag/app_diag.c/.h  委托公共10/22、APP资格和DID表
    board/                  版本记录的板级获取
    linker/                 APP独立scatter
  bootloader/
    src/main.c              Boot启动、调度、跳转/驻留
    src/diag/boot_diag.c/.h 静态六SID与U4 job调度
    src/upgrade/            boot_protocol、boot_image、boot_timing
    board/                  boot_target.c/.h，受限介质操作
    linker/                 Boot独立scatter
    tests/                  Host验证；legacy_protocol、legacy_readonly只作对照
  ...
templates/cvm0146_app/v2/ 与 cvm0146_bootloader/v2/  各自产品模板
 tools/prj/                 工程配置、模板和生成工程
 tools/prj/build/           构建挂钩、产物和配对验证
 tools/can_bootloader/      上位机、SREC/清单校验和模拟测试
```

当前 APP、Bootloader 各一个 Keil Target，分别由 `project.json`、Kconfig/板级配置、角色 catalog 生成工程及 manifest。PRJ 刷新只更新生成物，`src/`、`board/`、`tests/` 是手写资产。公共服务按角色源表引入，不生成独立重复 UDS core；Boot 的 production 构建及 MAP 约束拒绝旧 raw dispatcher、只读历史目标和 34/36/37 假成功入口，APP 继续拒绝 Boot 编程入口。旧 raw dispatcher 留在 Host 隔离 fixture，与当前工程不链接。

### 4.4 内存、时间和资源

| 项目 | 当前约定 |
|---|---|
| UDS 参数 | APP/Boot 均使用 258 B 接收及 8 B 响应配置；各 TU 一致 |
| Boot Flash | 0x00000000~0x0000FFFF，64 KiB |
| APP 逻辑槽 | [0x10000, 0xEF800)，894 KiB |
| 元数据扇区 | [0xEF800, 0xF0000)，2 KiB |
| 未纳入升级区 | [0xF0000, 0x100000) 与 DFlash/信息区 |
| 版本区 | Boot 0x400，APP 0x10400，64 B保留区；48 B实际记录 |
| APP 代码起始 | 0x10440，向量基址0x10000，MSP 0x2000F000 |
| 交接标记 | SRAM 0x1FFF03F8，8 B |
| 擦除 / 写入 / 逻辑补齐 | 2048 B / 256 B / 8 B 对齐 |
| P2 / P2* | 50 ms / 5000 ms |
| Boot job 总时限 | 120000 ms 的可见 link clock，不等于硬件命令截止 |
| 78 续发 | 1 s 可见时间或完成 4 个擦除步骤/32 个校验步骤 |
| APP 交接 job 总时限 | 5050 ms 的可见 link clock |

物理介质操作期间屏蔽 IRQ 可能丢 SysTick 时间；故保留已具备的 work-count 补充触发，不把软件时钟当作精确壁钟或新增 SDK 命令超时。Boot `job_submitted` 实际确认 TX0 后更新续发计时并允许下一步。固定第16号 TX 邮箱仅当前独立 EVB 轮询角色所有；CAN Driver 的异步业务入口不由本例程共用。

### 4.5 镜像提交和构建产物

```mermaid
flowchart LR
    D[34获准 / 78已确认] --> M[擦元数据]
    M --> E[逐扇区擦APP]
    E --> W[36 / 逐块写和回读]
    W --> V[37 / 全有效区CRC及向量]
    V --> C[256B section提交16B元数据]
    C --> R[实际回读成功 / DONE / 77]
    R --> X[11 01 / 51确认 / reset]
    X --> Q[冷启动独立重验]
```

元数据前 16 B：0~3 字节为逻辑长度（小端），4~7 为 CRC32（小端），8~15 为固定 commit tag。提交一次合法 256 B Section，余字节 FF，完成后读取整 Section 检查。元数据不随 APP 更新文件提前写入；单槽、单 Section 写并非掉电原子提交。冷启动只将匹配标记、合法长度、实际向量和完整介质 CRC 的镜像视为有效。

```mermaid
flowchart LR
    PRJ[PRJ v2 角色工程] --> PRE[BeforeMake / version.h]
    PRE --> A[AC6 APP独立链接]
    PRE --> B[AC6 Boot独立链接]
    A --> AA[AfterMake / APP检查及规范化]
    B --> BB[AfterMake / Boot检查及RAM路径]
    AA --> AP[app.srec + app.bin + manifest]
    BB --> BP[bootloader.srec + bootloader.bin + verification]
    AP --> P[离线配对检查]
    BP --> P
    AP --> PC[受限维护上位机]
```

构建前后处理统一见 [Keil 构建前后处理规范](../../04-工程规范/Keil构建前后处理规范.md)。两个角色的产物在 `project/<目标>/obj/<目标>/artifact/`；`verification.json` 与同次旧标记失效、实际 AXF/MAP/HEX 对应。本期 APP SREC 以有效地址数据为基础，填充空洞及 8 B 逻辑长度；512/256 B 等其他固定格式不混入现有合同。

上位机先独立解析 SREC、地址、长度和 CRC，产品配置提供诊断 ID、波特率等。当前经过验证的升级链是 APP-only，Boot 内部链接了受控 SRAM Flash 执行路径。**独立 Flash Driver 产物生成、下载及执行暂缓。** 上位机双文件选择及离线预检不是目标授权，未经单独评审不得执行外部 RAM 可执行内容。Boot 制造/调试产物和 APP 维修产物都可独立生成，配对校验不是发布签名或安全认证。

## 5. 失败语义与反例

| 条件 | 实际处理 | 避免的错误 |
|---|---|---|
| APP 无合格 Boot 记录/AVAILABLE | 不注册10；仍可读22 | 把单独APP当作可升级组合 |
| Boot 未获得维护资格 | 写相关请求响应22；无介质操作 | 上电或任意总线请求擦除 |
| Boot 34 非 READY | NRC24优先 | 无会话启动擦除 |
| 34 合格长度/格式/地址失败 | 13或31，原事务未启动 | 越界写Boot或保留区 |
| DOWNLOAD 中36非法长度/序号 | 首78确认后13/31/73并FAILED | 把错块当作正确块 |
| 37 长度错误或块未完成 | 13或24并FAILED | 未完整下载即标记有效 |
| 首78未真实确认 | 撤销资格或作业，不启动介质操作 | 上位机未知而开始写 |
| 断链/旧代际/不可确认发送 | 清旧RX，Abort，Boot关闭本次维护资格 | 旧事务在新链路继续写 |
| 介质操作失败 | 72并FAILED | 把失败写当成功 |
| 写已完成但应答不确定 | 不自动重放，保留实际介质事实 | 重写、序号重复、假回滚 |
| 51未真实确认 | 不主动软件复位 | 上位机不知是否退出维护 |
| 持久标记或CRC不一致 | 冷启不跳入该APP | 运行部分镜像 |
| ECC异常 / 硬件停滞 | 不能以超时模型保证恢复 | 将读异常误作空白/完整性通过 |

没有第二次发 36 的自动重试或直接重放 Flash 动作。原厂 CCIF/同步等待、ECC 真实异常和硬件迟到均须靠真实硬件行为与已批准操作处理。当前实验用维护资格由启动事实及介质检查组成，不是加密认证；CRC、SHA 与 version record 只用于完整性/追溯。单槽掉电仍有失去可运行 APP 的风险。

## 6. 证据边界与后续条件

| 已实现 | 设计目标/延期 | 尚未验证 |
|---|---|---|
| PRJ v2 单角色工程、构建钩子、配对及 SREC | 独立 Flash Driver生成/发布/受控装载 | 外部RAM驱动执行资格 |
| U4可选job排他、截止、取消、提交回调 | 完整量产鉴权、网络和产品权限 | 未授权真实攻击场景 |
| U5 APP共享10/22与78实际确认交接 | 产品扩展/诊断/EOL及真实负载策略 | 真实整车/负载 |
| U6 Boot六服务、唯一事务、真实TX门控 | 单槽以外方案另行评审 | A/B、Boot自升级、掉电原子性 |

| 阶段 | Host | 目标构建 | 独立 EVB |
|---|---|---|---|
| U3 PRJ迁移 | 通过 | 双AC6通过 | 1轮跨版本CAN升级通过 |
| U4 公共job | 双容量纯软件验证通过 | APP/Boot/legacy EVB构建通过 | 不单独启用生产作业的阶段 |
| U5 APP交接 | 31/31 | 双AC6 0E/0W | 两次定向升级通过；第二次新APP主动发起17.89 s、FC→CF最大4.5792 ms |
| U6 Boot集成 | 32/32；实际生产角色对旧wire及RAM介质差分 | APP/Boot双AC6 0E/0W、MAP门禁及配对通过 | 1/1定向完整升级通过；U5 APP FB246229 → U6 Boot 88C97911 → U6 APP CF832B57，160块，18.4877 s，FC→CF最大3.9118 ms |

本批 U6 在独立 EVB 上由旧 U5 APP 发起，升级前后 U6 Boot 有效 46400 B 不变，最终 U6 APP 有效 40952 B 及 16 B 提交元数据与正式构建产物/逻辑长度和 CRC 一致。观测 Cache/预取恢复、FSTAT 维持原健康状态，无新增 ECC 异常；没有读取全片未使用 PFlash，不代表掉电恢复、全片一致或长期可靠性验收。U7 长期压力、量产鉴权和独立 Flash Driver 均仍待单独验证。原始设备日志、镜像摘要和具体构建标识由专项验收记录管理。

部署到真实产品前仍需明确：量产刷写身份和授权、真实负载的维护/恢复条件、信号与网络管理的配合、最大物理 Flash 操作耗时与电源中断、介质异常/BUS-OFF 恢复策略。未完成产品需求的 SID 继续保持未注册。本版不修改 SDK/reg，不新增认证制度或扩大写入区域。

---

## 附录 A. 术语

- SID/DID：服务标识/诊断数据标识。PDU：不含 ISO-TP 帧首 PCI 的完整诊断消息。
- 78：ResponsePending（已受理请求仍未完成），不是正向最终应答；P2/P2*：服务应答间隔。
- TX 提交/TX 确认：前者为驱动受理，后者为该次控制器邮箱发送事实；二者都不是主机业务确认。
- image_valid：Boot 当前已确认的完整镜像事实，未核验与已证损坏不可混同。
- Boot 角色的 maintenance：独立台架维护准入，不是认证身份；S2：启动锁存的物理救援条件。

## 附录 B. 外部参考取舍

设计前阅读 CVM014x Bootloader 原厂设计指南 AN00325 全文，随后核对 cva_asw_m0146/cva_bootloader_m0146 工程。借鉴独立 APP/Boot、启动和维护阶段职责、公共协议文件组、介质操作边界和编译后处理，而非私有例程或算法。UFM 实际选用单槽、静态角色配置、公共 typed 协议与唯一镜像状态的更轻量路径。原厂独立 Flash Driver 的生成/执行模式仍保留为后续设计方向，非当前必需产物。未复制私有协议、鉴权材料、原厂文档图、例程号或代码。

## 附录 C. 精确源码与验证入口

| 阅读目的 | 源码/入口 |
|---|---|
| 公共状态推进 | `src/mid/uds/stack/uds.c/.h`：`dispatch`、`Uds_JobBegin`、`run_job`、`cancel_job` |
| 传输边界 | `src/mid/isotp/isotp.c/.h`：`IsoTp_Send`、`IsoTp_Abort`、`IsoTp_IsSending` |
| APP交接 | `project/app/src/main.c`：`reset_for_programming`；`src/diag/app_diag.c`：`programming_reply/submitted/cancel` |
| Boot角色 | `project/bootloader/src/diag/boot_diag.c`：`admit`、静态 `services`、`job_step`、`job_submitted` |
| 事务与元数据 | `project/bootloader/src/upgrade/boot_protocol.c`、`boot_image.c`、`boot_timing.h` |
| 硬件边界 | `project/bootloader/board/boot_target.c`、`src/boards/cvm0146_evb/diag/evb_link.c` |
| 构建与MAP | `tools/prj/build/build_hooks.py`、`check_targets.py`、`artifact_package.py`、`check_pair.py` |
| 真实角色Host测试 | `project/bootloader/tests/test_production_boot.py`、`test_boot_version.py`、`test_boot_core.py` |
| 公共job测试 | `tools/can_dbc_tools/tests/test_uds_job.py` |
| 当前配套工程说明 | [Bootloader README](../../../project/bootloader/README.md)、[BOOT-V1](../../../project/bootloader/BOOT-V1.md) |

