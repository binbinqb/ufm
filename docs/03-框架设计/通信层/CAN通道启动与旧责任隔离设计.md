# CAN 通道启动与旧责任隔离设计

**A2 实现说明 · 2026-12-25（冷启动资格与单路故障封闭）**。承接 [CanIf 受管通道设计](CanIf受管通道设计.md) 和 [CanSM/ComM 受管直通](CanSM-ComM受管直通设计.md)，系统要求见 [通信与网络管理系统设计](../../02-系统设计/UFM通信与网络管理系统设计.md)。本篇实现 A2a 首次受管冷启动试点、A2b 上层失效与单路故障处置。A2c 真实物理停止、旧 mailbox/producer 隔离后自动恢复和唤醒证据尚未完成，不使用冷启动资格替代。这里只解释最终代码；实际台架及最新验证边界见 [A2 专项验收](../../07-评审与验证/通信验收/A2-CAN通道启动与恢复验收.md)。

## 1. 为什么冷启动和恢复不等价

一条 CAN 通道的 MCU 状态、控制器邮箱、收发器管脚、驱动回调和 RTE 命令各有不同的生命期。一份新 RTE 信号或软件 epoch 不证明旧硬件邮件已销毁；即使当前控制器已恢复 ERROR_ACTIVE，之前的 Bus-Off 代际也可能发生变化。CLOSED 或软件 queue clear 只约束新业务，不撤回已提交硬件的帧。

A2 将资格限于独立 CVM0146 EVB probe 首次 POR，满足原厂初始化和实际读回，再由 CanSM 建立一个受管 epoch。**POR flag 只是来源资格**；还需独占启动路径、该通道首次准备、原厂 Configure 的 CAN RAM 清理、TJA standby/正常管脚读回、真实状态及代际复核。原厂 SDK/reg、CAN0/1/2/3 驱动和原配置时序不改。在当前证据不足处宁可无有效期、拒绝业务，不增加通用 HAL 层。

## 2. 受控试点和责任归属

~~~text
常规默认产品 → 原 board evb_can_init / canif_init（行为不改）
A1 managed 预设 → 静态绑 ComM/CanSM；无实际 START 资格
A2 cold_probe 预设
  sys_init → body_demo_init → comm_init（不经整板 evb_can_init）
  → 产品静态身份验证 + request(APP)/allow（仅 probe）
  → comm_rx_run / CanSM prepare
  → Board START 冷证据 → CanIf CLOSED attach → Board ENABLE
  → 真状态 + fence + open_epoch → AVAILABLE/FULL
  → 正常 DBC/RTE/APP
  → 异常 → CanIf 先 fail-closed → CanSM 后续单路 CONTAIN
~~~

独立预设 `configs/evb_body_demo_cold_probe.config`：CVM0146、120 MHz、Driver CAN0/1、CanIf + CONFIG_CAN_MANAGED、CONFIG_EVB_BODY_DEMO_COLD_PROBE，保留 Demo 原 DBC、原 RX/TX 队列 8/8；UART2 Console 115200、前台打印。现场首次镜像暴露标准库重定向缺项，当前探针配置已显式启用已有 CONFIG_IAR_REDIRECT=y，并在 scripts/prj.py 的 probe-only 校验中列为必需；UV5 原生 redirect.c 提供 __use_no_semihosting 和 fputc → console_putchar。该更正仅影响探针，不改变 SDK/reg、C 源或旧产品配置。受管分支和 cold probe 配置分别选择，没有自动将旧预设变成实板启动行为。CONFIG_EVB_BODY_DEMO_COLD_PROBE 只允许 EVB Body Demo managed，未启用该开关的 EVB 受管 START 仍返回 UNPROVEN，无自动申请运行。 工程配置校验 `scripts/prj.py` 为独立 cold probe 加一个命名明确的例外：只接受 managed EVB Body Demo + UART2 Console 的组合，要求所需驱动和生成配置一致；禁止非 Demo、其他 Console、存储/命令/额外驱动、RTOS 和低功耗等工作负荷，默认 Demo 的既有校验不被此例外放开。probe 在静态绑定完成后的 comm_init 调用真实 ComM 接口，各路 APP 请求并 allow；不改变产品 S2/S3/S4 原有定义，不把此刺激解释为日后产品唤醒需求。

| 模块 | A2 责任 |
|---|---|
| Board role（`board_cfg.c`） | CHECK 实际 bus/pin 归属（无硬件副作用）；START 冷证据及真实 TJA/MCU 初始化；ENABLE 读回；CONTAIN 一次尝试，记录可知的 STB pad，不宣布停机。 |
| CanSM（`can_sm.c/.h`） | 冷启动、唯一语义 epoch、失败隔离责任转移、有效业务关闭；A1 的 PREPARE/COMMIT/POLL 停止语义保持。 |
| CanIf（A0/A1 实现复用） | ISR 与前台队列、有效门、真实状态及 driver generation、sticky fault、镜像 epoch。先关闭软件入口、取消未提交的 SW TX；无物理停止承诺。 |
| 产品 `comm.c` | 保留 A1 的 RTE stale/permit_gap、业务 eligibility，probe 专用初始请求和一次性 Console 报告，不直接访问控制器寄存器。 |

## 3. 冷启动资格与正常调用链

### 3.1 来源、所有权、实际配置

板级 `managed_identity()` 检查 channel 与编译启用的真实 driver 指针，probe 仅取 CAN0/1 两路已编译引脚：CAN0 RX PE04/TX PE05/STB PC01，CAN1 RX PC06/TX PC07/STB PE13。TJA1042 STB high=standby、low=active；这两路板级 STB 非反相 GPIO。使用已有 `gpio_read_checked(gpio_t*)`，其负值保留错误，不将失败当成布尔高/低。

- `latest_reset_sources()` 使用原厂公开 `ResetDrv_IsResetCaused(&cvm_mcu.resetDrv,source)` 组装最近一次 reset bitmap。只接受 POR-only `0x00002000` 或已知 POR/LVR/PIN image `0x00003008`；其余（包括 WDG/SYS、未知组合、无 POR）返回 UNPROVEN，不认为 J-Link reset 或软件复位等于 POR。RM V2.5 pp247–250 的 RST_FLAG 与历史 latch 概念区分。
- `probe_start` 还要求该路 `can_init_status[ch] == EVB_CAN_NOT_STARTED` 且 attempted=false；先前若走过真实 board 旧初始化或已消耗本次资格，则不准入。attempted 在首次任何副作用前置位，重复调用不再尝试。老 `evb_can_init` 的配置、默认初始化行为和各路 GPIO 资源保持。

~~~text
CanSM start_port
  └─can_sm_port_prepare(START)
       └─ probe_start
           读最近 reset bitmap＋核实首次所有权
           ├─ cantrcv_tja1042_init（失败不操作未初始化实例）
           ├─ cantrcv_cfg → STANDBY → checked pad == 1
           ├─ gpio_cfg_h(RX) / gpio_cfg_h(TX)
           ├─ cfg->bus->init(完整 CAN_CFG_DEF)
           │    原厂 Configure 清 CAN RAM；POR 单独并非邮箱证明
           ├─ cfg->bus->status（真读、ERROR_ACTIVE）
           └─ checked pad 仍 1 → COLD_PROVEN、转交责任
  ├─ canif_managed_set_observable(true)
  ├─ canif_managed_attach（真实状态/代际基线；门仍 CLOSED）
  ├─ canif_managed_observe → 记录预期 generation
  ├─ can_sm_port_enable → NORMAL → checked pad==0 + ERROR_ACTIVE
  └─ canif_managed_open_epoch(token+1,expected_generation)
      统一 ingress/route 软件 fence + 最后真状态、代际、sticky 资格
      成功 → CanSM epoch valid、AVAILABLE/FULL
~~~

首次 epoch 从 0 无效到 token=1；只有最终开放成功才更新 owner。开门真实状态必须 ERROR_ACTIVE；运行中的单次 ERROR_PASSIVE 不冒充 Bus-Off。若初次状态读失败、attach residual callback、enable 失败、代际变化或最后资格不符，不能发布有效业务。

### 3.2 异常封闭的唯一一次处置

| 失败位置 | 责任/实际结果 |
|---|---|
| CHECK / reset/首次资格拒绝 | 未发生准备副作用，保持拒绝；不会调用 CONTAIN。 |
| TJA init 本身失败 | 记录 trcv_init 失败，不对未成功初始化实例做虚假 standby 清理。 |
| START 已有副作用但未转交 | board 内 `probe_contain` 一次；cfg、set STANDBY 的成功还要 checked pad high，失败或负读回仍为 UNKNOWN。 |
| COLD_PROVEN 之后、attach/enable/open 失败 | `port->board_owned=true`，CanSM `fail_port` 先使软件门 CLOSED、epoch invalid / FAULT_UNKNOWN，消耗 board_owned 再条件性派发唯一 CONTAIN；gate 关闭失败不再操作此物理角色。启动失败可解除已确认的软件附着，但 UNKNOWN 不假装可以安全恢复。 |
| 正常期观察到 status failure / Bus-Off / generation gap | CanIf 当即关门、锁存 sticky，下一次 owner 观察消费，按同一路唯一 CONTAIN；已进入 FAULT_UNKNOWN 的端口不因新健康样本自动 OPEN，其他路可继续。 |
| STOP COMMIT 已实际发生或结果含糊 | `committed()` 清除 board_owned，后续只走 A1 单一 POLL，不再同时调用独立 CONTAIN，即使门关闭失败或停止超时也不得伪造额外清理证明。 |

`probe_contain` 内先置 contained，再执行一次 `cantrcv_set(STANDBY)` 或对 UNKNOWN/UNINIT 调现有 `cantrcv_cfg`，读 checked STB。只有调用成功且 pad=1 为 STANDBY_PAD_HIGH；该结果仍是 MCU 引脚读回，不是实际 TJA 的内部状态/低功耗电流/无 ACK/无邮箱责任的证明。未知硬件/读回结果不再反复尝试。此处 `CONTAIN` 和 A1 正常 `PREPARE/ABORT/COMMIT/POLL` 分工明确，无新增 device table。

## 4. 精确观测与正常例子

probe Console 为证据，不是状态控制接口；`probe_report` 执行在业务 sync 后，每路首次 AVAILABLE 与首次 FAULT_UNKNOWN 各记录最多一次。无周期大量打印、无 ISR printf、不为了日志另读硬件。成功时两路各有如下序列（G 为该路实际、前后应一致的 driver Bus-Off generation）：

~~~text
A2 ch=0 reset_sources=00003008
A2 ch=0 prepare result=1 pad=1 state=0 generation=G
A2 ch=0 enable result=0 pad=0 state=0 generation=G
A2 ch=0 phase=2 reason=0 gate=2 epoch=1 valid=1 status_known=1 state=0 generation=G
~~~

此为格式和期望值，不是已采集的现场日志。POR-only 帧首位也可能为 00002000，CAN1 同样独立。Board 失败阶段为 `trcv_init`、`trcv_cfg`、`standby_pad`、`rx_pin`、`tx_pin`、`controller_status`、`standby_pad_after_config`、`controller_active`、`enable` 或起始 `prepare` 拒绝。无有效实际状态样本时打印 status=unknown，不从未初始化内容推断。prepare result=3 表示 UNPROVEN；4 表示 FAILED。contain result=9 且 pad=1 是 STANDBY_PAD_HIGH，8 是 UNKNOWN；业务 phase=6 表 FAULT_UNKNOWN，即便收发器请求 standby 成功也不是 STOPPED。最终 phase 行 status_known=false 时不可解读 state 数值。

正常 Host 示例：双路各自 cold proof 成功，RTE 初始无旧命令；S4 进入 REMOTE，CAN1 0x220 ALLOW（300 ms）在先，随后 CAN0 0x120 LampCommand（200 ms）与 CAN1 0x221 RGBCommand，新数据经真实 CanIf/DBC/RTE → APP → board_io 与周期报文。若 CAN0 在下一次真实状态采样出现 generation gap，只有 Lamp 关闭、CAN1 可继续；若 CAN1 权威断档则两组停止远程输出。A1 同轮 body_app 收尾仍保留，不因 cold probe 改写数据质量或按键逻辑。CanIf fault 在 TX 阶段发现时保存到下一轮前半，不能凭后续 ACTIVE 延续旧期。

## 5. A2a、A2b、A2c 的边界与下一步

| 分段 | 本次软件和角色做法 | 不能推出 |
|---|---|---|
| A2a 冷启 | 最近 POR 精确组合、首次所有权、原厂 CAN RAM 配置序列、真实 pad/status、独立最后开门资格 | 实际板 POR 通过、实际低功耗、B/其他所有 MCU 通道可启。 |
| A2b 异常隔离 | CanIf gate + sticky + generation/epoch、RTE/APP 失效、单路只一次 CONTAIN | 已进入硬件邮箱的旧 TX 被清掉，物理 controller 停止或者对端不会收到旧帧。 |
| A2c 物理停止/恢复 | 实际 EVB PREPARE 返回无副作用 UNSUPPORTED，COMMIT/POLL/ABORT 返回 UNKNOWN；没有 OLD_ISOLATED 正向恢复的真实实现 | STOPPED/NO_CONFIRMED，自动 restart，真实低功耗唤醒，时钟关闭后寄存器读安全。 |

后续 A2c 如确有产品所需，须明确 controller/mailbox/producer 和实际 status/clock 的安全读写边界、旧责任隔离、可撤销与不可逆提交，以及真实停止后一份独立 OLD_ISOLATED 证据。当前不改原厂 SDK/reg，不将 IRQ 解除、FLUSH_RX/TX、init(NULL)、收发器 STB 高、软件 fence 或 Bus-Off 当作硬件停止/恢复。B 阶段 CanNm 只能基于现有可知的受管事实，不把未经证明的 A2c 物理睡眠当作已可用。

## 6. 代码与独立验证

| 文件 | 功能 |
|---|---|
| src/tasks/Kconfig / configs/evb_body_demo_cold_probe.config | 选择独立冷探针、UART2 Console 与受管通道。 |
| scripts/prj.py / scripts/tests/test_build.py | 仅针对命名 cold probe 的配置入口校验及正/负用例。 |
| src/boards/cvm0146_evb/board_cfg.c | CAN0/1 实际身份、最近复位来源、TJA standby→原厂 CAN init→状态→enable，独立阶段日志和一次 containment。 |
| src/include/ulp/can_sm.h / src/mid/can_sm/can_sm.c | CONTAIN 角色/结果、board_owned 责任所有权与故障收口；正常停止事务维持 A1 边界。 |
| project/evb_body_demo/comm.c | probe 专用真实 ComM APP 请求、一次性的实际 gate/phase/state 报告，并复用已有 DBC/RTE。 |

实际板级角色、集成 Host 场景和目标预设构建证据单独入 07-评审与验证；外部设备抓包和烧录按独立台架批准后记录。原厂资料引用为 `CVA-CVM014x-RM-001 V2.5` pp247–250、575–577、603、616–617（复位/FlexCAN）；不随文公开私有原始 PDF。SDK 公开路径为 reset_drv、flexcan_drv 及现有 CAN Driver，保持原厂和 SDK 记录边界。


### 6.1 实板观察与当前资格边界

初版独立探针烧录且读回一致，但真实断电复电观察未得到 UART/CAN 证据。实际机器码证实初版有 semihost BKPT，当前重定向版本消除该缺陷并在实板获得 UART 日志；首轮失败现场未保全，不能将其认定为唯一根因。

第二轮用户确认复电，两路最近 reset bitmap 均为 0x00000808（FLS_INITIAL|PIN），进入 UNPROVEN/FAULT_UNKNOWN，软件门 CLOSED、epoch 无效，未进入实际 pad/status 读回；双路 CAN 无流量。此结果支持未授权时 fail-closed 合同，不代表真实 POR 资格或正向 CAN 业务已验证。RM V2.5 pp249–251 说明最新 POR 位可受后续复位影响，历史 sticky 与当前复位不同；开发板快速入门 V2.0 pp17–20 展示可选供电来源和调试接口。后续应先建立 MCU VDD 实际断电、独立上电及不受额外复位干扰的证据，早期只读锁存最新及历史完整掩码、将诊断主因与准入资格分开。当前不自动清 sticky、不扩大 POR 白名单，不凭用户电源动作或 VTref 推断实际 POR。物理 STOP/OLD_ISOLATED/唤醒仍保留原未支持边界。精确镜像、两次受限烧录/读回、日志结果和复验以对应 07 验收为准。

洁净公开 cold probe 的软件与实际目标复验（非新实板）见上述 [A2 专项验收第 9 节](../../07-评审与验证/通信验收/A2-CAN通道启动与恢复验收.md#9-洁净公开候选-a2-软件与目标复验)。
