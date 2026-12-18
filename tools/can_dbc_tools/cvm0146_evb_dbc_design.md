# CVM0146 EVK CAN0 / CAN1 DBC 设计

依据 `曦华科技CVM0146_开发板快速入门.pdf`（CVA-CVM014x-EVK-003 v2.0，表 1~8）和当前
`tools/can_dbc_tools` 生成器约束设计。DBC 文件：

- [cvm0146_evb_can0.dbc](../../src/mid/dbc/cvm0146_evb_can0.dbc)
- [cvm0146_evb_can1.dbc](../../src/mid/dbc/cvm0146_evb_can1.dbc)

工程配置：[cvm0146_evb.json](cvm0146_evb.json)（节点 `EVB`，输出目录 `src/mid/dbc/generated_evb/`，暂不覆盖
现有 bench 的 `generated/`）；应用映射：[cvm0146_evb_bindings.json](cvm0146_evb_bindings.json)。
这是板级 DBC 与生成工程，还没有替换默认的 `cvm0146.json` / `dbc_example.dbc`，也没有接入当前
`canif_cfg.c` 的 bench 适配器。`generated_evb/` 已按下面第 8 节生成，通用运行时在
`src/mid/dbc/comm_service.c/.h`。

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

**重要限制**：开发板没有真实的高边驱动芯片和负载电流采样。`EvbLoadCurrent`、`EvbActuatorState`、
`EvbFaultRecord`、`EvbConfigCmd` 里的过流/电流/阈值是**台架逻辑测试信号**：`LoadXCurrentMa` 可由电位计 ADC
模拟，用来把 HSD 式的“请求→导通→采样→故障关断→故障锁存→上报”逻辑跑起来；它们不是实车 HSD 测量值。
换到真实 HSD 硬件时只需要改信号来源/阈值配置，应用层与通信层的结构不变。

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

DBC 的 `GenMsgCycleTime` 只给周期；超时是策略，在 [cvm0146_evb.json](cvm0146_evb.json) 的 `messages` 里：

| 报文 | 周期 | timeout_ms | 约定 |
| --- | --- | --- | --- |
| EvbActuatorCmd | 50 | 200 | 超时 → 三个负载 fail-safe 关闭（`OutputsEnabled` 视为 0） |
| EvbRgbCmd | 100 | 500 | 超时 → RGB 输出关闭 |
| EvbTimeSync | event | 0 | 不监控，按事件处理 |
| EvbDiagRequest | event | 0 | 按 `DiagSeq` 配对，应用决定是否回超时 |
| EvbConfigCmd | 500 | 1500 | 超时 → 保留最后有效阈值；链路有效性另由心跳判断 |
| TesterHeartbeat | 200 | 600 | 超时 → link lost，撤销 Tester authority；应用决定 fail-safe（建议关闭负载） |

其它报文由 DBC 周期驱动：EVB 的 TX 周期报文由 `dbc_bind_run()` 按周期自动发送；无周期的 TX 报文
（DiagResponse、ButtonEvent、FaultRecord）为 `period_ms=0`，由应用在需要时调 `*_send()`。

## 7. 业务语义约定（给后续应用/适配层）

- `EvbActuatorCmd.OutputsEnabled == 0` → 立即关闭 Load0..2。
- `LoadXRequest` 为 `Invalid` → 拒绝该通道请求，**不得导通**；状态上报 `Invalid`/保持安全状态，由应用定义。
- `LoadXRequest == Blink` → 使用 `BlinkPeriodMs`/`BlinkOnMs` 在本地产生闪烁；`EvbActuatorState.LoadXDutyPct`
  反映当前实际占空比；`LoadXState` 仍是 Off/On/Fault/Invalid 四值。
- 故障判断用本地 ADC 电流与 `OvercurrentThresholdMa`/`FaultDebounceMs`/`InrushTimeMs`（来自 EvbConfigCmd）；
  过流/开路/采样无效的处理在应用层，**故障关断走本地路径，不等 CAN 状态帧**。
- `EvbActuatorState.StateCounter` 每个快照 +1；`EvbLoadCurrent.CurrentCounter` 同理；发送方维护回绕。
- `TesterHeartbeat.TestMode = InjectFault` 只用于台架注入故障；`Authority=0` 时 Tester 请求不应被接受。
- `EvbDiagRequest` 中未定义的 `DiagService` 必须回 `BadService`；`DiagSeq` 原样回显。

## 8. 落到通用通信层的建议

这版 DBC 是专门为了验证前面讨论的 mini COM + RTE 设计而准备的：

- 白名单映射见 [cvm0146_evb_bindings.json](cvm0146_evb_bindings.json)：60 条应用信号（20 in / 40 out），
  例如 `load0_request` ← `EvbActuatorCmd.Load0Request`，`load0_state` ← `EvbActuatorState.Load0State`，
  `load0_current_ma` ← `EvbLoadCurrent.Load0CurrentMa`，`button_s2_pressed` ← `EvbDigitalInputs.ButtonS2Pressed`。
  生成后的应用接口在 `src/mid/dbc/generated_evb/app_signals.h`：`app_signal_read_load0_request()` 返回
  `app_load0_request_t`（`APP_LOAD0_REQUEST_OFF/ON/BLINK/INVALID`）+ `app_signal_status_t{valid,generation,updated_ms}`；
  `app_signal_write_load0_state()` 等负责 TX 输出。
- 应用枚举由 cvm0146_evb_signals.json 定义，适配器负责 DBC 编码转换，`Invalid` 是业务值，和通信层 `valid=false` 分开。
- 重复信号名用于验证 `(channel, message, signal)` 身份模型；32-bit 信号用于验证 raw 整数精度不能过 float 中转；
  无周期/事件报文用于验证 timeout 策略；`TesterHeartbeat`/`EvbConfigCmd` 用于验证链路丢失（link_lost）语义。
- 生成物（18 个文件）：原有 11 个（`dbc_generated_canN` / `dbc_binding_canN` / `dbc_bindings` / Makefile）+
  `comm_signals.h/.c`（85 个信号的全量目录、descriptor、raw 访问器、RX 报文监视表）+
  `app_signals.h/.c`（63 个应用信号，包括 3 个本地使能） + `rte_comm.h/.c`、`rte_internal.h`。`comm_service.c/.h` 是手写一次的通用运行时，
  提供 `comm_service_poll(now_ms)` / `comm_service_read/write_*` 的 valid/generation/timeout 缓存。

## 9. 校验

```powershell
python tools/can_dbc_tools validate tools/can_dbc_tools/cvm0146_evb.json   # OK: 17 frames
python tools/can_dbc_tools inspect  tools/can_dbc_tools/cvm0146_evb.json
python tools/can_dbc_tools generate tools/can_dbc_tools/cvm0146_evb.json   # 18 files -> src/mid/dbc/generated_evb/
```

已实际验证：cantools strict load 通过；17 条报文 ID/名称唯一；所有信号有 receiver；EVB 方向
4 rx/4 tx（CAN0）、2 rx/7 tx（CAN1）；value table 全部在 bit 宽内；位布局无重叠；每条报文按
min/max 值 encode/decode 往返通过；`generated_evb` 的 18 个文件已生成，与 `comm_service.c`、`dbc_comm.c`
一起用 gcc `-std=c99 -Wall -Wextra` 编译通过，并通过运行时 harness：枚举/整型/32-bit 输入、scale 物理值、
signed 输出、TX 写字段、非法帧不改 generation/valid、200 ms 超时后 valid=false 且保留最后值。
默认 `cvm0146.json` 和当前固件的 `generated/` 未改动（旧 bench 的 11 个生成物仍保持原样）。
