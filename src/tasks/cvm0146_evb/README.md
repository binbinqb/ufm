# CVM0146 EVB 产品说明

从 [主循环](cvm0146_evb.c) 开始。先看 [板级初始化](cvm0146_evb_cfg.c) 和 [IO 采集与反馈](evb_io.c)，再看 [CAN 路由](canif_cfg.c)、[负载请求](evb_load_requests.c) 和 [灯控](bcm_lamp.c)。产品文件清单在 [Makefile](Makefile)，调试选项在 [Kconfig](Kconfig)。

改通信矩阵时编辑 config 下的 DBC 和 JSON。从仓库根目录执行以下命令。generated 由工具维护，里面的 rte 子目录保存应用信号接口。

~~~powershell
python tools/can_dbc_tools generate src/tasks/cvm0146_evb/config/cvm0146_evb.json
python tools/can_dbc_tools check src/tasks/cvm0146_evb/config/cvm0146_evb.json
~~~

## CAN0 / CAN1 DBC 设计

依据 `曦华科技CVM0146_开发板快速入门.pdf`（CVA-CVM014x-EVK-003 v2.0，表 1~8）和当前
`tools/can_dbc_tools` 生成器约束设计。DBC 文件：

- [cvm0146_evb_can0.dbc](config/cvm0146_evb_can0.dbc)
- [cvm0146_evb_can1.dbc](config/cvm0146_evb_can1.dbc)

[EVB 工程](config/cvm0146_evb.json) 使用节点 EVB。[板端适配器](canif_cfg.c) 在 `CONFIG_EVB_RTE=y` 时接入 `src/tasks/cvm0146_evb/generated/`。工具未指定工程时仍使用旧 bench 的 `cvm0146.json`，输出到独立的 `src/mid/dbc/generated/`。

[框架设计](../../mid/dbc/DESIGN.md) · [工具使用说明](../../../tools/can_dbc_tools/README.md) · [实施计划](../../../tools/can_dbc_tools/ROADMAP.md)

## 1. 板子资源映射

| 板级资源（快速入门表号） | 引脚 / 网络 | DBC 中的业务角色 |
| --- | --- | --- |
| 单色 LED ×3（表 3） | PTD1 LED_CTL_1 红，PTD3 LED_CTL_2 绿，PTA17 LED_CTL_3 蓝；低有效 | 逻辑负载 `Load0/Load1/Load2`（用 LED_R/G/B 表示），由 `EvbActuatorCmd` 控制、`EvbActuatorState` 反馈 |
| RGB 三色 LED（表 6） | PTD0 RGB_RED_PWM，PTE15 RGB_GREEN_PWM，PTE16 RGB_BLUE_PWM | `EvbRgbCmd` 下发模式/占空比，`EvbLedStatus` 回读 |
| 按键 ×3（表 1） | PTA12 SW_IN_1=S2，PTA13 SW_IN_2=S3，PTA14 SW_IN_3=S4；低有效 | `EvbDigitalInputs` 周期状态，`EvbButtonEvent` 边沿事件 |
| 电位计 ×2（表 2） | PTC14 AN_POT_1（ADC0_SE12），PTD2 AN_POT_2（ADC1_SE2） | `EvbAnalogInputs.Pot1Permille/Pot2Permille` |
| 外部电压采样（表 2） | PTC15 I_AN_VBAT（ADC0_SE13），分压系数 0.23 | `EvbAnalogInputs.BatteryVoltage`（V，1 mV 分辨率） |
| 3 轴加速度计 LIS3DHTR（表 5） | SPI1：PB14/PB15/PB16/PB17，INT1=PTD5，INT2=PTD6 | `EvbAcceleration.AccelX/Y/ZMg`（signed 16 bit，mg） |
| CAN0/CAN1（表 8） | TJA1044GT/3；CAN0 STB=PTC1，CAN1 STB=PTE13 | 两个 DBC 文件，500 kbit/s 经典 CAN（与当前 `evb_can_init()` 一致） |

**实板范围**　LED 回读验证开关状态，POT1、POT2 和电池分压验证 ADC 遥测。当前负载电流上报 NoSensor。板上没有真实 HSD 电流反馈，矩阵里的电流、故障、保护阈值字段供后续实现。下文报文清单描述协议覆盖面，已验证功能以第 9 节为准。

## 2. 节点与方向

- `EVB`：CVM0146 开发板固件（本项目）。
- `Tester`：Kvaser/上位机，或另一块作为对端的 CAN 节点。
- 每条 `SG_` 都写了 receiver（`EVB` 或 `Tester`），**没有用 Ford DBC 那种空的 receivers**。
  以 `node: EVB` 运行现有生成器时方向自动计算：CAN0 4 rx / 4 tx，CAN1 2 rx / 7 tx，无 `off` 报文。
- 标识符分配：CAN0 控制/反馈用标准 11 位 ID（0x100~0x1A0），事件/诊断用扩展 29 位
  （0x1A000010 / 0x1A000020 / 0x1A000021）；CAN1 遥测用标准 11 位（0x200~0x251），`EvbUptime`
  用扩展 29 位（0x18FF0030）。
- CAN0 的保留 ID `0x7DF, 0x7E0, 0x7E8` 继续留给现有 UDS（`canif_cfg.c`）。

## 3. CAN0 — 控制 / 执行 / 诊断

| ID | 报文 | 周期 | DLC | 方向 | 内容 |
| --- | --- | --- | --- | --- | --- |
| 0x100 | EvbActuatorCmd | 50 ms | 8 | Tester→EVB | `Load0/1/2Request`（Off/On/Blink/Invalid）、`OutputsEnabled`、`CmdCounter`、`BlinkPeriodMs`、`BlinkOnMs`、`CmdChecksum`、`ControlMode` |
| 0x110 | EvbRgbCmd | 100 ms | 4 | Tester→EVB | `RgbMode`（Off/Manual/Breath/Invalid）、`RgbRed/Green/BluePct`（0.5% 步进，0..100%） |
| 0x1A000010 | EvbTimeSync | event | 8 | Tester→EVB（扩展帧） | `HostTimeMs`（32 bit **Motorola**）、`SyncSeq`、`SyncEnable`、`SyncChecksum` |
| 0x1A000020 | EvbDiagRequest | event | 8 | Tester→EVB（扩展帧） | `DiagService`（Ping/ReadInfo/ClearFaults/Echo/SetDebug/Invalid）、`DiagSeq`、`DiagArg0..2` |
| 0x1A000021 | EvbDiagResponse | event | 8 | EVB→Tester（扩展帧） | `DiagService`、`DiagSeq`、`DiagResult`、`DiagData`（32 bit） |
| 0x180 | EvbActuatorState | 20 ms | 8 | EVB→Tester | `Load0/1/2State`（Off/On/Fault/Invalid）、`StateCounter`、`Load0/1/2DutyPct`、`StateChecksum` |
| 0x181 | EvbLoadCurrent | 50 ms | 8 | EVB→Tester | `Load0/1/2CurrentMa`（16 bit，0..5000 mA）、`CurrentValidity`（Valid/OverRange/NoSensor/Invalid）、`CurrentCounter` |
| 0x1A0 | EvbFaultRecord | event | 8 | EVB→Tester | `FaultChannel`、`FaultCode`、`FaultCount`、`FaultUptimeMs`（32 bit）、`FaultDetail` |

## 4. CAN1 — 遥测 / 输入 / 心跳

| ID | 报文 | 周期 | DLC | 方向 | 内容 |
| --- | --- | --- | --- | --- | --- |
| 0x200 | EvbDigitalInputs | 50 ms | 2 | EVB→Tester | `ButtonS2/S3/S4Pressed`、`AnyButtonPressed`、`InputCounter` |
| 0x201 | EvbLedStatus | 100 ms | 4 | EVB→Tester | `LedRed/Green/BlueOn`、`RgbMode`、`RgbRed/Green/BluePct`（与 CAN0 命令信号同名） |
| 0x210 | EvbAnalogInputs | 100 ms | 8 | EVB→Tester | `Pot1Permille`、`Pot2Permille`（0..1000）、`BatteryVoltage`（0.001 V/LSB，0..60 V）、`AnalogValid`、`AnalogCounter` |
| 0x220 | EvbAcceleration | 20 ms | 8 | EVB→Tester | `AccelX/Y/ZMg`（**signed int16**，-2000..2000 mg）、`AccelSeq`、`AccelValid` |
| 0x230 | EvbButtonEvent | event | 2 | EVB→Tester | `ButtonId`（S2/S3/S4/Invalid）、`ButtonAction`（Press/Release/Repeat/Invalid）、`EventCounter` |
| 0x240 | EvbConfigCmd | 500 ms | 8 | Tester→EVB | `ConfigSeq`、`OvercurrentThresholdMa`、`FaultDebounceMs`、`InrushTimeMs`、`ConfigValid` |
| 0x250 | EvbHeartbeat | 1000 ms | 1 | EVB→Tester | `AliveCounter`（4 bit，0..15）、`OperatingMode`、`FaultLatched`、`ComReady` |
| 0x251 | TesterHeartbeat | 200 ms | 1 | Tester→EVB | `AliveCounter`（同名信号）、`Authority`、`TestMode` |
| 0x18FF0030 | EvbUptime | 500 ms | 8 | EVB→Tester（扩展帧） | `UptimeMs`（32 bit）、`BootCount`、`ResetReason`、`BuildNumber` |

## 5. 覆盖的“多种情况”

- **规模**：2 个 DBC、17 条报文、85 个信号（CAN0 44，CAN1 41）；其中 4 条扩展帧、13 条标准帧。
- **周期**：20 / 50 / 100 / 200 / 500 / 1000 ms；5 条事件报文无周期（TimeSync、DiagRequest、
  DiagResponse、ButtonEvent、FaultRecord），对应 `period_ms = 0` 手动发送 / 无超时监控。
- **DLC**：1（两个心跳）、2（DigitalInputs、ButtonEvent）、4（RgbCmd、LedStatus）、8（其余）。
- **字节序 / 符号 / 位宽**：全部 Intel 之外有一条 32 bit Motorola（`HostTimeMs`，已验证编码为
  `12 34 56 78`）；3 个 signed int16（加速度）；1/2/4/8/16/32 bit 都有。
- **物理换算**：`0.5 %`（RGB 占空比）、`0.001 V`（电池电压）、`0.125` 等由现有 `cvm0146` 示例另行覆盖；
  本设计里已有 `Permille`、`mA`、`mg`、`ms` 等单位。
- **value table**：35 个信号带枚举（CAN0 16，CAN1 19），包括状态 4 值：
  - `LoadXRequest`: Off / On / Blink / **Invalid**
  - `LoadXState`: Off / On / Fault / **Invalid**
  - `CurrentValidity`: Valid / OverRange / NoSensor / **Invalid**
  - `DiagResult` / `FaultCode` / `OperatingMode` 等。
  所有 choice 都在信号位宽内（无 Ford DBC 中那种 2 bit 写 value=4 的越界）。
- **重复信号名（有意）**：`DiagService`/`DiagSeq` 同时出现在 DiagRequest 与 DiagResponse；`AliveCounter`
  同时出现在 EvbHeartbeat 与 TesterHeartbeat；`RgbMode`/`RgbRedPct` 等同时出现在 CAN0 命令与 CAN1 状态。
  通用信号的 key 必须是 `(channel, message, signal)`，不能只用 signal 名。
- **位布局**：每条报文都做过位掩码检查，无重叠；部分位留空作为 reserved，不叫 `Reserved` 信号。
- **计数器/校验**：`CmdCounter`、`StateCounter`、`CurrentCounter`、`InputCounter`、`AnalogCounter`、
  `AccelSeq`、`EventCounter`、`ConfigSeq`、`SyncSeq`、`DiagSeq`、`AliveCounter` 用于新值/丢帧/E2E 测试；
  `CmdChecksum`、`StateChecksum`、`SyncChecksum` 预留给后续 E2E 定义（当前 DBC 不定义 CRC 多项式，
  不要假装它们已被校验）。
- **请求/响应**：`EvbDiagRequest` → `EvbDiagResponse`，用 `DiagService + DiagSeq` 配对；`DiagResult`
  覆盖 Ok/BadService/BadArgument/Busy/NotSupported/Timeout/Invalid。
- **事件边沿**：ButtonEvent（Press/Release/Repeat）；FaultRecord 只由应用在故障边沿手动 `_send()`。

## 6. 超时（不写进 DBC，放工程配置）

DBC 的 `GenMsgCycleTime` 只给周期；超时是策略，在 [cvm0146_evb.json](config/cvm0146_evb.json) 的 `messages` 里：

| 报文 | 周期 | timeout_ms | 约定 |
| --- | --- | --- | --- |
| EvbActuatorCmd | 50 | 200 | 撤销三个远程请求，S2 本地控制仍有效 |
| EvbRgbCmd | 100 | 500 | 撤销远程调光，S3 本地调光仍有效 |
| EvbTimeSync | event | 0 | 不监控，按事件处理 |
| EvbDiagRequest | event | 0 | 按 `DiagSeq` 配对，应用决定是否回超时 |
| EvbConfigCmd | 500 | 1500 | 超时 → 保留最后有效阈值；链路有效性另由心跳判断 |
| TesterHeartbeat | 200 | 600 | 超时 → link lost，撤销 Tester authority；应用决定 fail-safe（建议关闭负载） |

其它报文由 DBC 周期驱动：EVB 的 TX 周期报文由 `dbc_bind_tx_elapsed()` 按周期自动发送；无周期的 TX 报文
（DiagResponse、ButtonEvent、FaultRecord）为 `period_ms=0`，由应用在需要时调 `*_send()`。

## 7. 业务语义约定（给后续应用/适配层）

- `EvbActuatorCmd.OutputsEnabled == 0` → 撤销 Load0..2 的远程请求。
- `LoadXRequest` 为 `Invalid` → 拒绝该通道的远程请求；状态上报 `Invalid`/保持安全状态，由应用定义。
- `LoadXRequest == Blink` → 使用 `BlinkPeriodMs`/`BlinkOnMs` 在本地产生闪烁；`EvbActuatorState.LoadXDutyPct`
  反映当前实际占空比；`LoadXState` 仍是 Off/On/Fault/Invalid 四值。
- 故障判断用本地 ADC 电流与 `OvercurrentThresholdMa`/`FaultDebounceMs`/`InrushTimeMs`（来自 EvbConfigCmd）；
  过流/开路/采样无效的处理在应用层，**故障关断走本地路径，不等 CAN 状态帧**。
- `EvbActuatorState.StateCounter` 按 20 ms 时间槽计算并回绕；`EvbLoadCurrent.CurrentCounter` 由其原有发布者维护。
- `TesterHeartbeat.TestMode = InjectFault` 只用于台架注入故障；`Authority=0` 时 Tester 请求不应被接受。
- `EvbDiagRequest` 中未定义的 `DiagService` 必须回 `BadService`；`DiagSeq` 原样回显。

## 8. 当前生成物和数据路径

[应用模型](config/cvm0146_evb_signals.json) 有 60 个信号。[通信映射](config/cvm0146_evb_bindings.json) 包含 20 个 RX 输入、40 个 TX 输出。三路负载控制结果由 evb_load_outputs_t 同轮传给 IO，反馈仍来自引脚回读。每帧校验通过后直接发布，保留入队时间。同帧 RX 共用有效性、更新时间和更新序号。EVB 不再依赖 comm_service 轮询缓存。

| 生成物 | 文件数 | 阅读入口 |
|---|---:|---|
| 两通道编解码、绑定、统一入口和根 Makefile | 11 | [CAN0 绑定](generated/dbc_binding_can0.c) |
| 通信信号目录与访问函数 | 2 | [comm_signals.h](generated/comm_signals.h) |
| 收发转换 | 2 | [rte_comm.c](generated/rte_comm.c) |
| 应用读写、共享类型、内部声明和子目录 Makefile | 5 | [rte/app_signals.h](generated/rte/app_signals.h) |

例如，CAN0 EvbActuatorCmd.Load0Request 映射到 load0_request。应用通过 `app_signal_read_load0_request()` 读取请求值和有效性。业务枚举 INVALID 与接收超时分别处理。发送到期时从应用变量准备快照，全部字段校验通过后再组帧。

## 9. 校验

从仓库根目录执行以下只读检查。旧 bench 预期 11 个文件，EVB 预期 20 个文件。

~~~powershell
python tools/can_dbc_tools check
python tools/can_dbc_tools validate src/tasks/cvm0146_evb/config/cvm0146_evb.json
python tools/can_dbc_tools check src/tasks/cvm0146_evb/config/cvm0146_evb.json
~~~

[主机回归与台架条件](../../mid/dbc/DESIGN.md#9-迁移与验收) 覆盖 RX 超时、旧帧隔离、TX 快照、队列拥塞和双矩阵切换。实板按验证对象选择脚本。

| 脚本 | 验证对象 |
|---|---|
| [RTE](../../../scripts/check_cvm0146_rte.py) | CAN0 控制与 GPIO 回读、CAN1 心跳授权与 ADC 遥测 |
| [双矩阵](../../../scripts/check_cvm0146_matrix_swap.py) | 更换 ID、信号位置及开关编码后，业务语义保持一致 |
| [S2](../../../scripts/check_cvm0146_s2_lamp.py) | LED_R 本地按键优先、按下及松开消抖、远程请求恢复 |
| [PWM](../../../scripts/check_cvm0146_pwm_dimmer.py) | S3 与 POT1 控制 RGB 红色通道，远程调光、CAN 反馈及波形抽样 |


### CAN1 EvbUptime.ResetReason

复位原因归 EVB 产品所有。RTE 初始值是 DBC 已定义的 Invalid (15)；启动在启用通信前采样一次，只读 `RCM_RST_FLAG`，不读、不清历史寄存器 `RCM_RST_SFLAG`。依据《CVM014x 系列产品用户手册 V2.5》§25.3.3–25.3.4（PDF 249–251 页），多源可同时置位，外部引脚复位可保留旧标志。单一 POR、WDG、SYS、LVR、MDMAP 分别上报 0、1、2、3、4；MDMAP 是 SWD 发起的系统复位，不等同于外部 PIN。手册给出的上电复位值 0x3008（POR+LVR+PIN）是唯一单列的组合，因为 POR 在其他复位时清零。其余组合（含实测 0x0808）、单独 PIN、未知或不支持的原因均上报 15。DBC 及其他字段不变。

## CAN-09.7 路由选择

仅在 DBC 和 EVB_RTE 同时开启时使用产品生成表。关闭 EVB_RTE 后，Bench 使用两条按通道分发的数据帧路由。启用 UDS 时先精确匹配诊断 ID。关闭 DBC 后按 UDS 开关保留诊断路由或使用空路由。详见 [配置评审](../../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-09.7-配置工具收尾与架构评审.md)。

## CAN-09.4 接收策略

启用 DBC 和 EVB RTE 时查看 [硬件滤波](generated/can_cfg.c) 与 [精确路由](generated/canif_tables.c)。诊断地址仍由 canif_cfg.h 提供，修改后重新生成。CONFIG_UDS 选择带诊断或无诊断的表。

### CAN0 EvbActuatorState：20 ms 周期状态

`rte_io_run` 在前台统一提交三路状态、三路 duty 和状态计数。GPIO 写失败但回读成功：状态为 FAULT，duty 仍取引脚样本；回读失败：状态为 INVALID，duty 保留最后一次值，首次为零。这个数是引脚逻辑而非负载电流或 PWM 实测。计数仍是 `(now_ms / 20u) & 255u`，不随单次组发布或发送确认递增。未提交过有效组时不发送默认状态；以后组被拒绝则周期读取上份完整提交，含原计数，不伪造新采样。保留的 StateChecksum 原始字段来源不变，本阶段不增加校验算法。

本试点的 Host、AC6 及 EVB 双通道抓包已通过；见 [DBC-03 验收](../../../docs/07-评审与验证/通信验收/DBC-03-EvbActuatorState发送组试点.md)。物理故障注入及实际功率负载未验证。
