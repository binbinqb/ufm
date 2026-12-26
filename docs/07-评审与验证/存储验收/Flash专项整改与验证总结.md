# CVM0146 Flash 专项整改与验证总结

**2026-12-26 · 主线复盘基线：`685f4e1`。** 本文从 UFM 的使用者和维护者视角解释这轮 Flash 改动的原因、真实代码、接口、故障行为及证据。范围为内部 DFlash 访问、FTFC 命令所有权和启动健康门控；邻接 FEE/NVM 只说明必要的结果交接。接口规范以[Flash 设计](../../03-框架设计/存储层/Flash设计.md)为准，硬件准入以[Flash04 设计](../../03-框架设计/存储层/Flash介质准入设计.md)为准。本次是已完成工作的文档复盘，不是新的实板实验，也不授权介质写擦。

## 1. 这轮整改解决了什么

原有 Flash 实现已经考虑 8 B phrase、1 KiB 扇区、先判空再编程、编程后比较、擦后判空以及任意字节读取。这些有价值的行为均保留，问题在于底层状态没有可靠传递到调用层。

| 原问题 | 可能造成的错误 | 现行措施 |
|---|---|---|
| 原厂 Read1s 返回通用 ERROR，UFM 将它解释为非空 | 访问错误或保护错误可能被当作确定非空，进一步引发擦除 | 明确区分物理非空、访问失败、保护、ECC、超时等结果 |
| 跨扇区判空遇到首个非空就退出 | 后段的介质故障没有被发现，整段健康性被误判 | 所有必要分段成功才发布 `blank`，无论前段是否非空 |
| 原厂同步等待 CCIF 无上限 | 调用迟迟不返回，外层无法用软件超时结束本次调用 | UFM 私有 checked 命令采用有限轮询；结果未知时锁定隔离 |
| 清旧状态时同时清除 ECC、总线标志 | 诊断现场丢失，另一个总线访问产生的错误可能被错误归因 | 命令前后观测快照；只清命令所有者可处理的既有 ACCERR/PVIOL |
| 整片默认窗口、旧整数 API 与 SDK 细节进入公共头 | 无法直接表达产品允许擦写范围，错误值易混用 | 统一显式分区、具名结果和五个公开接口 |
| checked 扩展原先在厂商文件内，普通旧入口也存在 | 原厂升级成本高，双所有者可能破坏隔离 | 将 checked 实现迁到 UFM 私有文件，并以源码、链接和负对照约束旧入口 |
| 整机启动没有核对 Flash 自动加载健康 | 即使禁用 NVM，加载异常时应用仍可能进入正常输出控制 | SYS-FL01 在正常产品启动前执行一次只读健康判定 |

**这轮的核心不是增加一个大而全的 Flash 管理层，而是把物理结果、介质状态、操作所有权三个边界写清楚。** 软件 FEE 仍决定哪份记录可信、哪一个扇区具有擦除资格；NVM 仍决定何时可以向业务报告保存完成。

### 1.1 改造前后架构

~~~text
初始版本 / 历史实现
APP → NVM → FEE → flash_Read / flash_Write / flash_Erase / flash_is_blank
                         │  手写整数返回、整片地址默认窗口
                         ▼
                  原厂 FlashDrv_* → 清旗 → 启动 → 等待 CCIF
                         │             └─ ERROR 无法区分完整原因
                         ▼
                       FTFC

D05 过渡方案
FEE → UFM checked 包装 → SDK 本地 checked 扩展 → FTFC
                        └─ 在途/隔离同时约束旧 SDK 路径

当前主线
APP → NVM → FEE → 显式产品分区 → flash_cvm0146.c（公开操作）
                                      │ 范围 / 对齐 / 分段 / 结果映射
                                      ▼
                              flash_ftfc_cvm0146.c（唯一命令所有者）
                              准入 → 参数 → 发令 → 可信终态/隔离
                                      │ 复用原厂类型、掩码和访问函数
                                      ▼
                                    FTFC

启动独立路径：SystemInit → 原厂 Mcu_Init / FlashDrv_Init
                            → SYS-FL01 FSTAT 健康门控 → 正常系统服务
~~~

现在 UFM 只维护一套 CVM0146 Flash 路径。没有额外的设备管理器、MemIf、OSAL、动态请求队列、RTOS 专用 Flash 驱动或通用 PFlash/Bootloader 写擦服务。当前命令是同步操作，未来如产品需要 RTOS，仍可以由单一存储任务调用同一驱动。

## 2. 以真实地址走一遍：一笔 8 B 写入与再读取

以下是现行接口的正常路径示例，前提是控制器和介质已获得准入。它不是当前 EVB 的实测记录或一条待执行的测试命令。

取 EVB FEE 页 64 的首条记录：区标记占 64 B，目标地址 `0x10010040`，数据 `41 00 00 00 00 00 00 00`，产品授权区 `[0x10010000, 0x10010800)`。

~~~text
flash_program(&fee_region, 0x10010040, data, 8)
  ├─ flash_probe → Read1s(8 B) → 目标确认空白
  ├─ ftfc_program_checked
  │      ├─ PRSPGM(8 B) → 编程命令完成并核对错误
  │      └─ PRSCHK(期望字节) → 确认一致
  └─ FLASH_OK（只证明已请求的 phrase 全部验证通过）

flash_read_checked(&fee_region, 0x10010041, dst, 1)
  ├─ 计算 phrase 起址 0x10010040，字节偏移 1
  ├─ flash_probe → 确认这个 phrase 非空
  ├─ ftfc_read_checked
  │      ├─ PRSCHK(FF...) → ECC 预检
  │      ├─ AHB 对齐的 32 bit 读 × 2 → 确认总线状态
  │      └─ PRSCHK(刚读回的 8 B) → 核对实际字节
  └─ 返回 FLASH_OK，dst[0] = 00
~~~

一条 phrase 的成功并不等于整个 FEE 记录已提交。若 FEE 还需写入记录余下部分和索引，必须分别等待这些操作的完整结果；NVM 再按块地址回读、CRC 与请求数据验证确认业务写完成。

## 3. 公共接口如何收敛

现行公共头：[src/include/ulp/flash.h:14–91](../../../src/include/ulp/flash.h#L14-L91)。头文件直接包含标准 `stdbool.h`、`stddef.h`、`stdint.h`，不引入 `ulp/sys.h`、MCU 结构体、SDK 寄存器定义和旧平台条件树。

### 3.1 产品的显式分区与地址规则

| 量 | 当前值 | 含义 |
|---|---|---|
| `CVM_DFLASH_BASE` | `0x10000000` | CVM0146 DFlash 起址 |
| `FLASH_PAGE_SZ` | 1024 B | 单物理擦除扇区 |
| `FLASH_BYTES` | 128 KiB | UFM 允许的低区物理窗口，非整个物理容量 |
| `PHRASE_BYTES` | 8 B | 采用厂商 `FLASHDRV_PHRASE_SIZE`，最小编程单元 |
| `flash_region_t` | `uintptr_t start; size_t bytes;` | 调用者显式提供其拥有的、完整扇区对齐区域 |
| EVB FEE 区 | `[0x10010000, 0x10010800)` | 页 64/65，共 2 KiB，现有生产 V1 格式 |

驱动 `contains()` 不直接计算未经验证的 `addr + bytes`；先检查正长度和下边界，再按 `offset = addr - region->start` 判断 `offset < region->bytes` 且 `bytes <= region->bytes - offset`。`allowed()` 还检查分区非空、起址/大小均为完整扇区并位于低区物理窗口内。私有层会再次检查 SDK 句柄、缓存物理基址、`FEATURE_DFLASH_SIZE` 与当前 `dflashsize`，形成公共分区和控制器能力的双边界。

例如在 EVB 两页区中，`0x100103F8` 起的 16 B 探测是合法的两个 8 B 分段；`0x10010800` 起的任何正长度访问都越过该产品区域，即使该地址仍落在低区物理窗口。驱动不会把其他产品尚未分配的地址当作本产品可擦权限。

### 3.2 现行五个公开 API

| API | 准入条件 | 返回含义 |
|---|---|---|
| `flash_probe(region, addr, bytes, &blank)` | 非空、8 B 起址和长度对齐、显式区域内 | `FLASH_OK` 才交付空/非空，其他结果保持输出不变 |
| `flash_read_checked(region, addr, dst, bytes)` | 任意正长度字节范围、非空目标指针 | `FLASH_OK` 才证明全部 `bytes` 可用 |
| `flash_program(region, addr, src, bytes)` | 8 B 对齐、完整目标确认空白、源数据稳定 | 所有 phrase 经编程与比较均成功 |
| `flash_erase_sector(region, addr)` | 一个扇区起址、拥有整扇区 | 已证实整扇区空白；本来空则不擦 |
| `flash_observe_timeout(&info)` | 已隔离且观测结构有效 | `true` 只表示产生被动隔离观测，绝不表示原请求成功 |

旧的 `flash_Read`、`flash_Write`、`flash_Erase`、`flash_is_blank` 及整片默认入口随 Flash01 收敛退出；现有产品通过 `flash_region_t` 和 `flash_result_t` 明确访问边界。不把“已读字节数”“0 代表擦除成功”“负数错误”继续混在公开接口内。现行 `FLASH_OK` 的枚举值为 0。分区拥有者不得传入虚构区域；驱动校验地址和几何，不承担应用级区域授权管理。

### 3.3 实际返回值：为什么错误不是一个布尔量

| `flash_result_t` | 说明 |
|---|---|
| `FLASH_OK` | 当前公开操作的完整物理合同得到确认 |
| `FLASH_INVALID` | 参数、对齐、范围、底层实例条件非法 |
| `FLASH_BUSY` | 本次发令前发现占用、完成中断、挂起或自加载尚未完成等拒绝条件 |
| `FLASH_ACCESS` | EEE 有效或明确访问错误 |
| `FLASH_PROTECTED` | 命令保护错误 |
| `FLASH_ECC_CORRECTED` / `FLASH_ECC_UNCORRECTABLE` | 本次访问路径出现可纠正 / 不可纠正 ECC；都不是成功 |
| `FLASH_PRIOR_ECC_CORRECTED` / `FLASH_PRIOR_ECC_UNCORRECTABLE` | 入口已有 ECC 证据，拒绝操作，不能归因到本次地址 |
| `FLASH_IO` | 总线、自动加载等故障，或不能精确映射的 I/O 结果 |
| `FLASH_VERIFY` | 编程后比较失败、擦后仍非空等验证不成立 |
| `FLASH_NOT_ERASED` | 编程前已确定目标有内容 |
| `FLASH_OUTCOME_UNKNOWN` | 命令已经启动，未获得可信终态 |
| `FLASH_QUARANTINED` | 控制器处于既有隔离，不继续正常命令 |

物理判空另有 `flash_blank_t`：`FLASH_BLANK` / `FLASH_NONBLANK`。这两者都不是错误返回码；只有 `FLASH_OK` 时输出才可信。复合操作中的后段 `BUSY`、`IO`、`VERIFY` 等失败也不证明此前未提交任何硬件命令；例如第 2 个 phrase 的比较失败，第 1 个 phrase 已完成并不会撤销。

## 4. 代码内部怎么处理命令和数据

### 4.1 判空：必须能排除后段错误

[flash_probe()：68–95](../../../src/drivers/flash/flash_cvm0146.c#L68-L95) 先校验整个范围及对齐，然后以距下一个扇区边界的长度为上限逐段调用 `ftfc_section_checked`。物理 Read1s 命令 `SCTRD1S` 一段不得跨扇区；参数为该段 phrase 数减一，因此 1024 B 的完整扇区为 128 phrase、参数 127。私有入口也独立检查该限制。

~~~text
16 B 探测：0x100103F8 → 0x10010407
  页64                                 页65
  [末 8 B ────────] | 页界 | [首 8 B ────────]
    Read1s #1  非空          Read1s #2  成功且空
            └──────────────────┴─→ FLASH_OK + FLASH_NONBLANK

反例：第 2 段出现 ECC 或访问错误
    第 1 段非空 ──→ 仍继续第 2 段 ──→ 返回错误，blank 不发布
~~~

因此擦除、编程的前置决定不会根据一个提前结束或不健康的片段作出。若某一段错误，当前探测结束并返回该错误，而不是继续发起更多依赖命令。

### 4.2 任意字节读取：先物理证据，后交付数据

[flash_read_checked()：97–132](../../../src/drivers/flash/flash_cvm0146.c#L97-L132) 将请求向下对齐到 phrase，每次仅取尚需的字节。若 Read1s 确认物理空白，直接生成 `FF`，不盲目通过 AHB 读取尚未编程的 phrase；否则走 [ftfc_read_checked()：274–296](../../../src/drivers/flash/flash_ftfc_cvm0146.c#L274-L296)：

1. `ftfc_compare(..., NULL)` 使用 `PRSCHK` 做 ECC 预检。预检期望全 FF，但有效的非空字节必然可能不匹配，所以仅当本命令的其余错误检查均通过时，将该预检比较不符解释为正常；任何 ECC/访问/总线错误仍返回失败。
2. 读取两个对齐 `volatile uint32_t` 单元，从 AHB 取得完整 8 B，然后读取 FSTAT 检查访问错误。
3. 将读取值放入局部 phrase 缓冲，再通过独立 `PRSCHK` 与完整 8 B 回读字节比较。通过后才把该 phrase 的目标部分交给外部缓冲。

这里的“全 FF”与“没有有效记录”不同；FEE 必须依可信索引判断存在性。跨多个 phrase 时，如果后面失败，外部 `dst` 可能包含已复制前缀；合同明确要求调用者丢弃整次读取的全部缓冲，不把其中任何一部分当作已确认的记录。

### 4.3 编程：先整体证空，逐条完成确认

[flash_program()：134–160](../../../src/drivers/flash/flash_cvm0146.c#L134-L160) 先 `flash_probe` 全部目标；仅确定空白才进入逐 phrase 循环。若已非空则返回 `FLASH_NOT_ERASED`，不擅自改做擦除。私有 [ftfc_program_checked()：298–318](../../../src/drivers/flash/flash_ftfc_cvm0146.c#L298-L318) 提交 `PRSPGM`，命令终态成功后，以原始请求字节执行 `ftfc_compare` 作独立确认。

编程完成事件与比较成功事件是两件事。即便编程命令成功，若后续比较超时，整次调用仍返回结果未知；任何后续自动重写相同 phrase 都可能破坏真实介质状态。更上层只有经新的有效介质资格及完整冷启恢复流程，才能重新决定提交或迁移。

### 4.4 擦除：单扇区、调用者授权、擦后再证空

[flash_erase_sector()：162–182](../../../src/drivers/flash/flash_cvm0146.c#L162-L182) 的实际路径：

~~~text
验证 1 KiB 起址及分区 → probe(整扇区)
  ├─ 明确空白 → FLASH_OK（零擦除命令）
  ├─ 错误 → 返回错误（零擦除命令）
  └─ 明确非空 → SCTERS(RETRY) → 确认终态
                                 └─ probe(整扇区)
                                     ├─ 空白 → FLASH_OK
                                     ├─ 仍非空 → FLASH_VERIFY
                                     └─ 错误 → 对应失败
~~~

Flash 层不自动选择备用区或销毁旧记录。FEE GC 必须先证明迁移目标和提交标记完整，才把已经拥有擦除资格的源扇区交给 Flash；地址合法、读到 FF、无保护位都不是独立的擦除许可。

### 4.5 FTFC 命令与控制器的职责边界

现行私有接口见 [flash_ftfc_cvm0146.h:29–91](../../../src/drivers/flash/flash_ftfc_cvm0146.h#L29-L91)，只供 Flash 包装层调用。实际四种物理命令沿用原厂枚举：`SCTRD1S` 0x01、`PRSCHK` 0x02、`PRSPGM` 0x03、`SCTERS` 0x05；扇区擦除使用 `FLASHDRV_SCTERS_RETRY`。这些是底层实现细节，不进入 FEE/NVM/APP 公共接口。

~~~text
ftfc_prepare()                     ftfc_run()
  检查句柄、地址、长度                复查快照及门控
  检查唯一 owner 状态                  设置 IN_FLIGHT
  读取一次 FSTAT                     使用原厂单掩码函数启动 CCIF
  检查 FCNFG、状态/ECC/EEE            有限轮询 → 整字终态快照
  清本命令拥有的旧 ACCERR/PVIOL         按错误优先级与 opcode 解释
  写入 FCCOB opcode / address       ├─ 可信终态：READY（成功或明确失败）
  调用者填写本命令剩余参数              └─ 不可信：QUARANTINED
~~~

代码对应 [ftfc_prepare() 133–178](../../../src/drivers/flash/flash_ftfc_cvm0146.c#L133-L178) / [ftfc_run() 180–224](../../../src/drivers/flash/flash_ftfc_cvm0146.c#L180-L224)。命令参数写入前和真实发令前各重新准入；即使另一故障源在填写 FCCOB 过程中留下新证据，也不会简单地清旗再继续启动。原厂 `FtfcReg_SetFstatCcif`、`FtfcReg_SetFstatAccErrF`、`FtfcReg_SetFstatProtViolF` 已采用单掩码写，UFM 不另建寄存器定义或对整个 FSTAT 读改写。

## 5. 错误、超时与晚完成：为何必须保留隔离

### 5.1 状态快照与错误次序

[ftfc_gate()：103–129](../../../src/drivers/flash/flash_ftfc_cvm0146.c#L103-L129) 的准入顺序如下：

| 首次门检所见 | 本次行为 |
|---|---|
| 完成中断已启用，或擦除处于挂起 | BUSY；不写 FCCOB、不发命令 |
| FL_ERRF=1 | IO；保留故障证据 |
| FL_DONE=0 或 CCIF=0 | BUSY；不等待不明旧操作 |
| 已有 FTFC/AHB 多错 ECC | PRIOR_ECC_UNCORRECTABLE |
| 已有 FTFC/AHB 单错 ECC | PRIOR_ECC_CORRECTED |
| 读碰撞或总线响应错误 | IO |
| 缓存 EEE 已有效，或实时 EEEVLD=1 | ACCESS |
| 上述均无 | 才允许继续准备命令 |

收到可信终态后，[ftfc_errors()：82–100](../../../src/drivers/flash/flash_ftfc_cvm0146.c#L82-L100) 按 `ACCERR → PVIOL → DED → SEC → FL_ERRF/RDCOLERR/RSPERR` 检查；同一次观察优先判断明确错误，只有其余错误全部不存在时解释 MGSTAT0。Read1s 的比较不符表示非空；普通编程/比较操作的比较不符表示验证失败；前述 ECC 预检是明确的特例。单错也不作为正常业务成功，因为本产品当前没有经过实板证明的单错接受、刷新或恢复策略。

### 5.2 运行状态机与超时不是失败回滚

~~~text
                    已经正常配置参数
                         │ 写 CCIF 启动（不可当作未执行）
READY ───────────────────▼ IN_FLIGHT
  ▲                           │
  │ CCIF + 加载健康 + 非挂起   │ 预算耗尽 / 终态不可信
  │ 成功或明确错误             ▼
  └─────────────────      QUARANTINED
                            │
                            ├─ 新命令 → FLASH_QUARANTINED
                            ├─ 被动 observe → 状态更新所见，不发令
                            └─ 普通 SDK Init 不能解除

新的系统生命周期：重新初始化静态 owner；仍需重新核验硬件状态、介质与上层索引，
                  不能以复位动作代替恢复成功的证据。
~~~

`FLASHDRV_CHECKED_POLL_LIMIT` 当前为 1,000,000 个 CCIF 轮询次数，非毫秒计时器。代码不依赖 SysTick、不关中断、不在轮询内自动喂看门狗。预算耗尽或 CCIF 已置位却存在挂起、未完成加载、加载错误等不可信终态时，记录首次未知命令的地址和 opcode；`dflash_owner` 锁存 QUARANTINED。此处“超时”包括失去可信终态，而不仅是轮询数字耗尽。

### 5.3 晚完成、复位与后续重建

[ftfc_observe_timeout()：66–79](../../../src/drivers/flash/flash_ftfc_cvm0146.c#L66-L79) 只读取状态和挂起标志。公开 `flash_timeout_info_t` 包含第一次未知命令的 `address`、`opcode`、观察时 `controller_status`、`suspended`、`completed_late`。后一字段的判据是 CCIF=1、FL_DONE=1、FL_ERRF=0、非擦除挂起；它仅说明此时所观察的控制器满足该终态条件，**不确认这次命令成功、不消除其他粘滞错误，也不解除隔离**。

隔离中重复观察有原始首命令身份，不重新执行，不清旗。重新调用原厂 `FlashDrv_Init` 只是更新句柄/几何/EEE 缓存，不能修改 UFM 私有静态 owner；当前没有在线恢复或“Reset Flash Driver”解锁 API。新系统生命周期可初始化该静态状态，但必须重验介质及 FEE 索引，不能把普通软复位当作真实 POR 或数据安全的证明。

### 5.4 中断、RTOS 和真实时序

`dflash_owner` 是私有状态，不是线程互斥锁。完整公开请求（包括整体判空、各 phrase 及最终比较）必须由一个前台上下文独占执行，不允许 ISR、另一个 RTOS 任务、原厂回调或调试器并行发令/读取在途存储块。FreeRTOS 若未来启用，先保留一个存储任务所有者；只有真实并发需求再增加必要的请求交接，不复制裸机/RTOS 两套 Flash 驱动。

原厂 Datasheet V2.2 §5.3.1 表23 的特定条件：系统 160 MHz、Flash 8 MHz、EEE 关闭。RETRY 擦一扇区典型 2.91 ms、最大 20 ms；单 phrase 编程典型 63.51 µs、phrase 检查典型 13.61 µs、整扇区 Read1s 典型 15.50 µs。后三项不是表列最大值；实际系统配置、连续命令、ECC/中断、总线竞争和 WDG 的余量未知。单条命令的轮询计数有限，不能据此声称整个 128 KiB 复合请求满足前台时限或已实现真正异步 Flash 驱动。

## 6. 为什么先修改 SDK，又恢复原厂

这里要区分两个相似名称：**台账 FLASH-01 指 D05 的历史 SDK 补丁；路线 Flash01 指后续 UFM 显式分区接口的收敛。**

| 阶段 | 实际 Git 记录 | 具体改变与理由 |
|---|---|---|
| D05 历史 SDK 补丁 | [`636c7ab`](https://github.com/binbinqb/ufm/commit/636c7ab482e0be8b98071a15287d71843f857d74) | 只改三份厂商 Flash 文件；增加 checked 命令、一次 FSTAT 读取、旧入口隔离门控。不把原厂所有旧同步等待都改成有界 |
| D05 UFM 接入 | [`d63a795`](https://github.com/binbinqb/ufm/commit/d63a7951a2546b6345f81e0e4a48ca080a90c69e) | typed 结果、判空、读写、擦除、超时观察及 Host 夹具。旧整数 ABI 暂保留 |
| Flash01 | [`e1141e4`](https://github.com/binbinqb/ufm/commit/e1141e467dc8ea977bcc17ad0ebf81ed6f757a5d) | 去旧整数接口及公共头的 SDK 间接依赖；显式分区统一，保留原物理合同 |
| Flash02 | [`da40cb8`](https://github.com/binbinqb/ufm/commit/da40cb8b80cfe8fd16a69523d930a4cfbac4969c) | 确立唯一 UFM FTFC 命令所有者迁出方案及闭合验收门 |
| Flash03 迁出 | [`182fe65`](https://github.com/binbinqb/ufm/commit/182fe65105c37d8ef88e93f693c27312d63d4ae6) | checked 命令主体和状态迁入 `flash_ftfc_cvm0146.c/.h`，包装层改内部调用，Makefile 纳入私有对象 |
| Flash03 原厂恢复 | [`4011f60`](https://github.com/binbinqb/ufm/commit/4011f60c4ddb72e0fe7a977a1df5ca547de420e9) | 单独恢复原厂三个文件，更新补丁台账；只允许完成组合一起发布 |
| Flash03 验收 | [`1b3910c`](https://github.com/binbinqb/ufm/commit/1b3910c8fe0a957a09a3a7041982e8867325b252) | 差分、故障注入、owner guard 及设计/验收记录 |
| Flash04 | [`d0ba735`](https://github.com/binbinqb/ufm/commit/d0ba7353037df34e492267b1cfe4ca4d4ad3f11d) | 真实介质资格和制造配置评审，未改生产代码 |
| SYS-FL01 | [`b9c088a`](https://github.com/binbinqb/ufm/commit/b9c088af3c49fa884f02697a39baa044eaeb608f) / [`a1c0b76`](https://github.com/binbinqb/ufm/commit/a1c0b7600be92bc1c4f78eb1d81eaf71b23a1de8) | 自动加载健康门控、回归及独立验收文档 |

历史问题的实际 SDK 源码是 `FlashDrv_CommandSequence()`：同步操作启动后等待 CCIF，最终将 ACCERR、PVIOL、MGSTAT0 汇总为通用 ERROR。上层不能在阻塞未返回期间执行自己的超时检查，也无法从通用 ERROR 还原硬件状态。历史补丁最初放在厂商层以共享命令所有权；后来确认以唯一 UFM 私有接口加生产入口封闭即可实现同样行为，才有能力撤销这个 SDK 依赖，而非无条件绕过原厂。

SDK 恢复不能单独执行：原历史补丁也拦截旧 SDK 命令、IRQ；恢复原厂后该门控不再存在，若旧入口仍可达就会形成第二所有者，破坏超时隔离。Flash03 先迁出 UFM 消费者，再另提交三份原件；最终组合经审和实际构建后才推送。恢复原厂不等于将运行时 checked 路径退回原厂无界等待。

三份恢复的文件与 [初始导入 `50d796a`](https://github.com/binbinqb/ufm/commit/50d796a24373105e4e1a238aa6b7e13f72abc372) 及实际 CVA_MCU_SDK_M01xx_2.2.4_KEIL 原件逐字节相同：

| `src/cpu/cvm0146/sdk/` 下文件 | 原厂 SHA256 |
|---|---|
| `drivers/flash/flash_drv.c` | `ee54ca4f9cb067bae04ce5f985f7fe3d0f31fd09dce50fb45b07b83d0aa71fda` |
| `drivers/flash/flash_drv.h` | `6d9dce64af0988afccea0acf1a114e0d9bbb0139a4ebefab69dd4f651eb3b5ac` |
| `reg/ftfc_reg.h` | `e2a618f1d9a5b0f24a0ce88678df945781807373e4fbe14966dd06bfcb1aea5e` |

Flash03 对照的 142 个受跟踪 SDK/reg 文件仅恢复这 3 个，其余 139 个保持不变。此结论只适用于本次 Flash 原件恢复；不能宣称全 SDK 已无任何本地补丁，历史 WDG-01 另有独立台账。恢复范围先获明确批准用于隔离候选，验收完成后另获明确授权进行主线分单元合入。D05 历史补丁形成早于逐补丁事前批准门槛，台账无倒填批准。今后仍遵守[SDK/reg 补丁台账](../../../src/cpu/cvm0146/SDK_PATCHES.md)中的先报告、具体批准、独立提交原则，并保留原厂许可注明。

**实际封闭证据：** Flash03 EVB MAP/fromelf 只保留原厂 `Mcu_Init → FlashDrv_Init → FlashDrv_GetEeeEn`；checked 命令来自 `flash_ftfc_cvm0146.o`。`SystemInit` 保留原厂 FCNFG 总线读时序配置，FTFC IRQ18/19/21 为原厂弱处理自环。源审计[flash_owner_guard.py](../../../scripts/tests/flash_owner_guard.py)及[负对照](../../../scripts/tests/test_flash_owner_guard.py)约束旧 SDK 入口、非法私有调用、寄存器写与别名；目前不是 `make prj` 自动步骤，也不证明任意未来指针/二进制旁路都不存在。未来每次加 Flash 消费者、诊断、Bootloader 或更新厂商包，必须重验源码、链接和向量。

## 7. 为什么 Flash04 和 SYS-FL01 不能省略

### 7.1 物理 DFlash、软件窗口与 EEE 的区别

~~~text
CVM0146 内部 DFlash 地址空间（低地址在上）
0x10000000 ┌──────────────────┐
           │ 低128 KiB         │ UFM 现行实现窗口
0x10010000 ├─ 页64/65：FEE V1 ─┤ 2 KiB 的现有分区（DFPROT bit4）
0x10010800 ├──────────────────┤
           │ 未分配不等于空闲 │
0x1001F800 ├─ 页126/127 候选 ──┤ 2 KiB 待资格验证/独立授权（DFPROT bit7）
0x10020000 ├──────────────────┤
           │ 高128 KiB         │ EEE 开启时为 EEE 备份区；关闭后普通 DFlash
0x10040000 └──────────────────┘
~~~

原厂 CVA-CVM014x-RM-001 V2.5 p320/图32-5：EEE 关闭时物理 DFlash 共 256 KiB；EEE 有效时低 128 KiB 仍位于普通 DFlash 地址范围，高 128 KiB 用于 EEE 备份。然而通用 DFlash Read1s、phrase 检查/编程和擦除命令在 EEE 有效时会受访问条件限制（p328–331），不能因为低区地址存在就宣布 UFM 可读写。现在 UFM 的 `FLASH_BYTES` 仍只允许低 128 KiB，原厂 `FlashDrv_Init` 上报 256 KiB 也不会自动扩大软件窗口。

硬件 EEE 与板外 AT24C128 EEPROM 是不同资源。更改 EEE 制造配置不是普通 APP 初始化功能；资料表明加载字段与安全/保护配置及可恢复性有关。Flash04 核查后保留当前板，不擅自清旗、更改 EEE 或尝试全片擦除。若缺少供应商已配置且可恢复的介质证明，继续做 Host 和软件设计，而非绕过 EEE gate。

### 7.2 整机启动健康门控与存储资格分开

[sys_cvm0146.c:50–67](../../../src/lib/sys/sys_cvm0146.c#L50-L67) 增加只读检查，位置在原厂 `Mcu_Init` 和可选复位原因采集之后、正常平台和产品钩子之前：

~~~text
Mcu_Init → RST 事实采集（按配置） → FSTAT 单次完整读取
                                    │ 保存 static volatile startup_flash_fstat
                                    ├─ FL_DONE=1 & FL_ERRF=0
                                    │    → 原 sys_timer / __sys_init / time / GPIO
                                    │    → LED / Console / WDG / __sys_ready
                                    └─ 否 → 原风格 NOP 等待循环，正常产品启动停止
~~~

| 状态 | 整机 | 软件 FEE |
|---|---|---|
| FL_DONE=1、FL_ERRF=0、EEE=0 | 继续启动 | 尚需 Flash04 介质准入 |
| FL_DONE=1、FL_ERRF=0、EEE=1 | 继续启动 | 现行软件 FEE 无通用命令资格 |
| FL_DONE=0 | 停止后续产品启动 | 未确认 |
| FL_ERRF=1 | 停止后续产品启动 | 不可使用 |

读取一次的是本新增健康门控，并非整个 `Mcu_Init` 只访问一次 FSTAT。它不依赖 NVM/Console 配置，不主动改输出、清旗、发命令、喂狗或复位；若已有 WDG，可能独立复位。原厂 startup/SystemInit、Mcu_Init 已执行，故不能以该门控证明最早期电气安全、所有引脚或中断安全，也不能保证诊断值跨复位保留。EEE 有效不代表自动加载故障，不能为存储不可用就一律停止整机。

## 8. 与 FEE/NVM 的正确衔接（不改变层次）

在 [nvm_cvm0146.c:19–85](../../../src/mid/nvm/nvm_cvm0146.c#L19-L85) 中，`fee_region` 明确页64/65，`writable()` 调 `flash_probe`；只在确定非空时返回 `FLS_STATE_NOT_WRITABLE`。`program()`、`fetch()`、`erase_sector()` 各调用对应 checked API，`checked_state()` 将未知/隔离映射到 `FLS_STATE_UNKNOW`、任一 ECC 分类映射到 `FLS_STATE_ECC_ERROR`，其余失败保持所属操作错误。这确保 FEE 不会用驱动操作失败、未完成或无法观察的物理证据判断“非空可回收”。

D03 已在 V1 修复异常介质的拒写保护，D04 已对迁移目标独立恢复和回收前置进行软件验证。FEE01 选定三区轮换保留上一检查点，FEE02 完成私有 V2 字节编解码与只读冷启解析，FEE03a 完成分步只读扫描及 Host/目标验收。它们并未将 V2 接入 EVB 生产存储、增加物理分区或允许写入。FEE03a 的每步最多一次回调/read≤64 B、probe≤1024 B，均不跨页；这是扫描器的回调合同，不是 Flash 真正异步命令或毫秒时限。后续追加/GC、V1 迁移、NVM 冗余仍需单独实现和验证。

详见 [D03 联合验收](D03-FEE双区冷启动与联调验收.md)、[D04 回收验收](D04-FEE回收迁移与断电一致性验收.md)、[FEE02 私有 C 验收](FEE02-V2-C编解码与冷启解析验收.md)、[FEE03a 分步验收](FEE03a-V2冷启动分步状态机验收.md)，不在本 Flash 复盘另行重复存储层完整设计。

## 9. 我们究竟验证到了哪里

用例数按原专项记录列出，不相加成一个无含义的大数字。Host 使用真实 C 实现及硬件模型，证明命令/数据/结果的一致性和故障路径；目标 AC6 构建和链接分析证明实际工程可交付的编译边界；仅真实台架能够证明硅片时序、电气及物理介质行为。

### 9.1 Host 与双独立审查

| 单元 | 已有软件验证证据 | 明确限制 |
|---|---|---|
| D05 | 31 个正式控制器场景、14/14 定向负对照；独立功能/规范审查复核同一候选，并补独立时序/所有权场景 | 当时的旧 UFM 接入仍使用历史 SDK 扩展；不等于现在原厂代码已实测 |
| Flash01 | checked Flash 和 NVM 联合夹具通过，公共头严格 C99 单独包含测试 | 不声称新实物命令成功 |
| Flash02 | 原厂资料、生产调用及迁出条件评审；旧实现现场重新运行 5/5 unittest（35.064 s），包括 31 个正式 Flash 场景及 GC 70 镜像各两次冷启 | 实施前基线，不是 Flash03 新候选验收 |
| Flash04 | 原厂资料、介质准入评审；沿用 Flash03 软件与目标证据 | 文档阶段，无代码变化、无新实物运行 |
| Flash03 | 最终 7/7 unittest（60.665 s）；33 个共同 Flash 场景逐条核对 16 B FCCOB 轨迹和全部 128 KiB 模拟介质；16 个 NVM 联合场景完整命令轨迹和 2 KiB 介质一致 | 历史基线 `da40cb8` 与候选实际 C 差分，不以现行重复调用自身作 oracle；实物仍待验 |
| Flash03 邻接回归 | 70 份 GC 中断镜像各两次冷启、23 操作错误、8 介质异常、4 容量场景通过；编程后比较、读预检及读后比较超时分别验证 | 仅模型掉电和故障；不是实际 Flash 断电 |
| SYS-FL01 | 原版启动红测：8 套配置 × 9 状态 = 72，48 异常仍进 ready；候选 72/72，48 异常停止、24 正常对照启动顺序不变；最终完整 18/18 Host（86.669 s） | 模拟单次 FSTAT、原厂结构及系统调用顺序，不代签物理 POR 或输出安全 |
| FEE03a 邻接私有代码 | 最终 44/44（32.542 s），515 切点、257 代表性回调故障、401 取消位置；读/判空页界和分步语义 | 不链接产品、不写介质；不是新增 Flash05 运行证据 |

Flash03 与 SYS-FL01 各经独立功能/规范审查，并独立真实目标构建。详细验证来源：[D05](D05-CVM0146-DFlash命令与故障隔离验收.md)、[Flash03](Flash03-FTFC迁出与原厂恢复验收.md)、[SYS-FL01](../基础运行验收/SYS-FL01-Flash启动健康门控验收.md)。日志摘要、被测源码与可重复测试命令由这些原始验收记录维护，原始日志不进入公开仓库。

### 9.2 实际目标构建、资源与 SDK 封闭

D05 历史候选 EVB 114/114 编译单元、TurnLamp 77/77，均零错误零警告；该版本 `Code/RO/RW/ZI`（B）分别为 `217132/13180/2616/23052` 与 `86616/2516/472/9512`。这是当时真实的整机基线，并非可与今天跨多个模块的版本简单相减。Flash03、SYS-FL01 则有相邻阶段的同配置核对，实际数据如下。

| 目标（现有认可配置） | Flash03 编译单元 | Flash03 Code / RO / RW / ZI（B） | SYS-FL01 Code / RO / RW / ZI（B） |
|---|---:|---|---|
| EVB（存储启用） | 118 | 226148 / 13140 / 2624 / 23636 | 226188 / 13140 / 2624 / 23636 |
| TurnLamp | 80 | 90448 / 2436 / 488 / 9552 | 90492 / 2436 / 488 / 9556 |
| EVB Body Demo | 83 | 122980 / 3396 / 1088 / 10532 | 123024 / 3396 / 1088 / 10536 |
| A1 受管试点 | 85 | 130064 / 3444 / 1176 / 10552 | 130108 / 3444 / 1176 / 10556 |
| A2 冷启探针 | 89 | 148768 / 4700 / 1176 / 10952 | 148812 / 4700 / 1176 / 10956 |

以上两个阶段的五预置均为原生工程全量 AC6 / MDK 构建，0 错误、0 警告。Flash03 相对迁出前，EVB TU 117→118、Code 净减 16 B，RO/RW/ZI 不变，另外四个无存储产品 HEX 在固定版本信息下逐字节相同。SYS-FL01 相对 Flash03，EVB Code +40 B、净 ZI 不变；其他四个 Code +44 B、ZI +4 B。这是实际整机资源变化而非单函数节省，不能用它推断运行时间。FEE03a 最新五目标保持上述 SYS-FL01 等价资源，固定版本信息后 HEX 相同，未链接私有 `fee_v2_*` 符号。

Flash03 另以 `make export` 验证独立导出项目：私有头与 118 个编译输入字节一致，导出 AC6 118/118、0 错误、0 警告，导出 HEX 与原生候选相同。五原生目标及导出映像的 SDK/IRQ 调用边界已核对。后续 SYS-FL01 没有改变导出模板，本单元仅五原生目标；不把历史导出证据冒称本轮又执行。除 EVB 外四目标不启用该软件存储链，故构建通过仅证明平台共用及链接裁剪，不是 5 台设备实际写擦测试。

### 9.3 历史实板观察与本次未验项

| 时间/单元 | 实际观察 | 不能由此推断 |
|---|---|---|
| D05 | 只读状态 `0x00101280`、`0x03101280`；两者 EEEVLD=1、CCIF=1、FL_ERRF=0，后者同时存在 AHB 单错和多错 | 不能把全局历史 ECC 定位到 FEE 地址，不能承诺备份可恢复；没有真实 D05 写擦测试 |
| Flash01 | 隔离探针镜像关闭 FLASH_NVM/NVM_CMD。越界或不对齐请求 `FLASH_INVALID`，输出哨兵未改变；真实 `0x100103F8` 起 16 B 跨扇区 probe 返回 `FLASH_ACCESS` | 没有取得真实介质空/非空的结论；只读拒绝不等于正常写擦通过 |
| Flash01 恢复 | 已恢复原 TurnLamp 并校验 1 MiB PFlash，9 秒内 0x182/0x183 分别 91/180 帧，无错误帧；恢复后另一次只读 FSTAT 为 `0x00101280` | FSTAT 不是 probe 瞬间的采样；通信恢复不证明 DFlash 写擦或 DFlash 数据健康 |
| Flash03 / Flash04 / SYS-FL01 / FEE03a | 本阶段按各自记录完成 Host、原厂评审或实际编译；没有新板测 | 不声称得到实际 RETRY 擦时间、ECC 故障注入、晚完成、启动加载故障或掉电恢复证据 |

本次整理文档没有访问硬件。板上未改 EEE 配置、未擦写 DFlash、未通过清 ECC 或重配置掩盖状态。现有板只能作为历史 EEE 有效观测的具体样本，不能认定所有 CVM0146 都维持同样配置。

## 10. 剩余工作：何时关闭 Flash 专项

| 门槛 | 目的 | 当前状态 |
|---|---|---|
| Flash04 制造/介质准入 | EEE 关闭真实配置来源、FL_DONE/FL_ERRF 健康、实际 POR、保护与区域归属、无未解释 ECC/总线错误 | 原厂资料/软件评审已完成，实物资格未确认 |
| SYS-FL01 实板 | 真实 POR、自加载状态与启动可观测点；软复位与待机恢复分别确认 | Host/五目标通过，实板未测 |
| Flash05 独立资格镜像 | 只读适配、禁止 FEE/NVM 自动初始化写入、无未授权写擦与信息区入口，MAP/链接可复核 | 介质准备和独立授权待定 |
| Flash05 物理验证 | 在已证明拥有的专用扇区中分别确认判空、编程/比较、读取、单扇区擦后判空及邻区不变 | 目前未执行；页126/127 只是候选非许可 |
| Flash05 实际时间和故障 | 测 Flash 命令端到端、可用 WDG 余量、前台与 ISR、ECC/AHB/RWW 以及可恢复的异常行为 | 无实物时延和完整异常证据 |
| D06 条件延期 | 硬件 CRC 等待有界、AUTO 软件回退及首次 HW/AUTO 使用准入 | 生产 V1 当前产品块及绑定 CRC8 走软件实现；私有 V2 格式使用软件 CRC32。现有 EVB 已编入硬件 CRC 路由，按执行基线暂停运行会触发硬件的 Shell 命令；首次产品或 Bootloader 使用 HW/AUTO 前重开 |

资格顺序是**制造配置可证 → POR 后被动健康观察 → 区域及保护确认 → 独立只读镜像 → 单独批准 Flash05 写擦**。未消除 EEE 不可用、保护、历史 ECC 或未知所有权时，不能以为了通过测试为由绕开门槛。若有新的独立器件，优先使用供应商确认 EEE 已关闭且可恢复的介质；不把原厂 InfoRegion 示例当成无损量产配置流程。

待真实介质合格后，优先获得 Flash05 的基本物理事实和最坏可观察时间，再决定是否需要分步物理命令或异步接口；若裸机仍可满足实际产品时限，不为此提前引入 RTOS。真实掉电、擦除中断、强制 ECC 和寿命试验应另行确定风险及范围。若未来引入 Bootloader/PFlash 或第二命令消费者，先重开所有权和区隔离设计，不直接复用当前私有 FTFC 入口绕过公共分区。

**结论：** 现行 CVM0146 Flash 软件链的物理返回、显式分区、命令所有权、错误保留和超时隔离已经有独立代码/Host/AC6 证据，三份历史厂商 Flash 文件已恢复原厂。SYS-FL01 修复了独立的整机启动健康门。软件专项可以继续作为 FEE/NVM 的稳定基础；真正的实板写擦和量产介质准入仍未关闭，不能据此宣布存储已经完成最终硬件验收。

## 附录：直接阅读入口及复核来源

| 想理解什么 | 精确入口 |
|---|---|
| 产品能调用哪个接口 | [flash.h](../../../src/include/ulp/flash.h#L14-L91) |
| 范围、对齐、四类操作、返回映射 | [flash_cvm0146.c](../../../src/drivers/flash/flash_cvm0146.c#L19-L196) |
| 私有 FTFC 入口及参数 | [flash_ftfc_cvm0146.h](../../../src/drivers/flash/flash_ftfc_cvm0146.h#L29-L91) |
| owner、状态门控、终态与隔离 | [flash_ftfc_cvm0146.c](../../../src/drivers/flash/flash_ftfc_cvm0146.c#L44-L224) |
| Read1s / ERASE、预检、编程与比较 | [flash_ftfc_cvm0146.c](../../../src/drivers/flash/flash_ftfc_cvm0146.c#L226-L318) |
| 恢复原厂的初始化及原普通命令 | [flash_drv.c](../../../src/cpu/cvm0146/sdk/drivers/flash/flash_drv.c#L46-L117)；[厂商操作枚举](../../../src/cpu/cvm0146/sdk/drivers/flash/flash_drv.h#L122-L153) |
| 原厂定义及 W1C 单掩码写 | [ftfc_reg.h](../../../src/cpu/cvm0146/sdk/reg/ftfc_reg.h#L417-L519) |
| 启动健康门 | [sys_cvm0146.c](../../../src/lib/sys/sys_cvm0146.c#L50-L98) |
| 现行 EVB 存储分区和结果交接 | [nvm_cvm0146.c](../../../src/mid/nvm/nvm_cvm0146.c#L19-L85) |
| 原厂修改许可及恢复记录 | [SDK 补丁台账](../../../src/cpu/cvm0146/SDK_PATCHES.md) |

原厂资料定位（详见[Flash04 评审](Flash04-DFlash介质准入评审.md)）：CVA-CVM014x-RM-001 V2.5 p320–324（容量、分区、保护），p325–331（RWW、通用命令）、p336–338（复位与 FSTAT），Datasheet V2.2 p21 表23（条件化时序），ECC 应用指南 V2.0 p9 与勘误 V2.3。这里给出资料位置及已核查的结论，不分发原厂手册。

既有相关测试入口：[Flash Host](../../../scripts/tests/test_flash_cvm0146.py)、[NVM/FEE 联合 Host](../../../scripts/tests/test_nvm_cvm0146_checked.py)、[所有权门禁](../../../scripts/tests/test_flash_owner_guard.py)、[启动门](../../../scripts/tests/test_sys_flash_startup.py)。复现 Flash03 历史差分需按其专项验收指定干净历史基线并设置 `UFM_FLASH_HISTORICAL_ROOT`；没有这一输入只能运行候选测试，不得声称历史差分。生产配置、真实硬件、完整测试输入及版本必须分别记录。
