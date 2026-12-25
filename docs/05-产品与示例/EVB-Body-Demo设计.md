# CVM0146 EVB Body Demo 产品设计

**V0.2 · 2026-12-25 · C2 软件验收及产品安装检查时点的设计说明。后续冻结 C2 的实板观察及洁净公开候选的软件/目标复验分别记录，洁净候选未做新实板。** 本文说明产品如何配置和运行；版本、Host、目标和实板的证据分级见[EVB Body Demo 验收](../07-评审与验证/通信验收/EVB-Body-Demo验收.md)。

## 1. 产品边界

这是一套独立的 EVB 应用：用板上三只单色灯、RGB PWM、三只按键、两个电位器、名义 VBAT 和双 CAN 验证从报文接收到实际应用输出、再到状态上报的完整路径。独立产品为 `project/evb_body_demo/`，沿用 UFM 的板级对象和通信基础模块。

只使用 CAN0/CAN1 的 Classic CAN，500 kbit/s。台架只接独立 EVB 和板载资源。没有实际功率负载、负载电流、光学或实车验证，也不启用诊断、LIN、CAN2/3 或非易失存储。CanNm、CanSM、ComM 不属于此产品。

~~~text
板载按键／POT ─────────────┐
                            ▼
CAN0/1 ISR → CanIf 队列 → DBC/RTE 完整命令组 → body_app 仲裁／相位
                                                  │
                                                  ▼
     CAN0/1 ← CanIf ← DbcComm/TX ← demo_signals ← board_io 写入与观察
~~~

## 2. 一次完整走查

1. 开机请求三只单色灯 OFF，前台初始化 RGB 引脚、MFT2、ADC0/1，再建立两个 CAN 通道。S2/S3/S4 稳定释放 20 ms 后各自武装。
2. 本地 S2 稳定按下 20 ms，红灯锁存翻转，`0x181` 发布一次确认边沿，`0x180` 周期上报请求、驱动接受与引脚逻辑回读。POT1 读到 2500 mV 对应 50%；POT2 读到 2000 mV 选择绿色。
3. S4 切到 REMOTE，两个命令组先进入等待。CAN1 输入 `0x220`、DLC2、`02 11`，表示 ALLOW。APP 观察到许可后，以当前两命令组代次建立基线。
4. 随后 CAN0 收到 `0x120`、DLC6、`09 2A F4 01 FA 00`：红 ON、绿 BLINK、蓝 OFF，周期 500 ms、亮 250 ms。CAN1 收到 `0x221`、DLC8、`01 19 32 64 F4 01 FA 00`：三路 SOLID 25/50/100%。各端口完成帧级检查后发布整组，APP 只读 RTE，判断控制源和闪烁相位，再调用板级输出。
5. `0x180` 每 50 ms、`0x280` 每 100 ms 报告灯和 RGB 状态。同参数命令续期，保持已开始的闪烁相位。

## 3. 资源、数据和所有权

| 部件 | EVB 配置 | 所有权 |
|---|---|---|
| 单色灯 R/G/B | PD01/PD03/PA17，低有效 | `board_io` 唯一写入。产品屏蔽与绿灯共用的系统 LED 回调。 |
| S2/S3/S4 | PA12/PA13/PA14，低有效 | `board_io` 读取逻辑量；`body_app` 决定消抖、边沿和模式。 |
| RGB | PD00/PE15/PE16 AF4，MFT2 CH0/6/7 | `board_io` 私有引脚描述符；MFT2 1000 Hz、满量程 100，统一初始化一次。 |
| POT1/POT2 | ADC0 AIN12 PC14／ADC1 AIN02 PD02 | 每 10 ms 尝试采样，观察各 ADC 的 scan 计数。 |
| VBAT | ADC0 AIN13 PC15 | 板级驱动已应用 1/0.23 比例，产品只换算为名义 mV。 |
| CAN0/CAN1 | CAN0 PE04/PE05、STB PC01；CAN1 PC06/PC07、STB PE13 | `comm` 各持一组 RX fence、端口状态和故障代次。 |

| 总线 | ID | 报文 | 方向/DLC | 周期或超时 |
|---|---:|---|---|---|
| CAN0 | 0x120 | LampCommand | RX/6 | 超时 200 ms |
| CAN0 | 0x180 | LampState | TX/6 | 50 ms |
| CAN0 | 0x181 | ButtonEvent | TX/6 | 每个确认边沿请求一次 |
| CAN0 | 0x182 | ButtonState | TX/2 | 100 ms |
| CAN1 | 0x220 | RemoteAuthority | RX/2 | 超时 300 ms |
| CAN1 | 0x221 | RgbCommand | RX/8 | 超时 300 ms |
| CAN1 | 0x280 | RgbState | TX/8 | 100 ms |
| CAN1 | 0x281 | AnalogState | TX/7 | 100 ms |
| CAN1 | 0x282 | Heartbeat | TX/8 | 500 ms |

9 帧共 65 字段。线级定义以产品 `config/can0.dbc` 和 `config/can1.dbc` 为准；`evb_body_demo.json` 绑定通道、节点和超时；`signals.json` 定义应用类型及默认值；`bindings.json` 定义映射。20 份 DBC 生成件由工具重建，`generated/ulp/config.h` 是独立构建配置。

`AnalogState` 的 POT1 和 VBAT 是 Intel，POT2 16 位从 bit 23 起为 Motorola。POT1/POT2/VBAT 分别取 1234/4660/12000 mV 且全 VALID 时，DLC7 为 `D2 04 12 34 E0 2E 15`。raw 单位为 mV，DBC 物理缩放为 0.001 V，`0xFFFF` 表示不可用。普通状态由 `demo_signals` 根据产品状态和板级观测发布；按键事件先写完该事件所有字段再请求一次。

## 4. 时序和失效

~~~text
每轮：取 now_ms → RX 状态及旧帧边界 → DBC 超时／RX 分发
   正 elapsed：I/O 采样 → APP 决策 → 输出写入 → 事件／周期信号发布
   所有轮次：处理 TX → 观察端口缓存并锁存已见断档

LOCAL ── S4 ──→ REMOTE 等待 ALLOW
  ▲                    │
  │                    ▼
  └── S4 ─────── 已记录基线，各组等待新代次
                       │
                       ▼
                 各组独立 REMOTE 执行
                 掉许可后回等待 ALLOW
~~~

| 条件 | 产品语义 |
|---|---|
| RX ID、IDE、RTR、精确 DLC 或范围错误 | 不更新整组、不续超时。合法 INVALID 会刷新整组，应用按对应语义降级。 |
| CAN0 不可信 | 只撤销远程单色组。CAN1 许可及 RGB 命令均合格时，RGB 继续。 |
| CAN1 不可信、许可丢失或同批 DENY→ALLOW | 两组远程输出请求 OFF。恢复 ALLOW 只记录基线，待各组之后的新合法代次。 |
| 刚切 REMOTE 或已观察的端口断档恢复 | 先失效对应已发布组并重新建立 fence。软件队列的旧帧隔离不等于取消控制器已持有的帧。 |
| 零 elapsed | 不新增 pre-RX 硬件轮询，仍消费缓存/锁存状态和收发队列。TX 批后立即记录已观察故障；未被观察的物理变化可能留到下一次硬件状态读取。 |
| RGB 任一可选 AF 配置失败 | 私有描述符仅进入产品显式配置，不进入全局 GPIO 注册段。未就绪时跳过 PWM init/set，报告 FAILED 和 255；不代表全部硬件已关断。 |
| PWM 写入失败 | 逐路尝试 OFF，分别记录 SAFE_OFF 或 FAILED/255，失败后按 20 ms 限流重试。 |
| GPIO 写错／读错 | 写错为 FAULT；负读值为 UNKNOWN；仅对于已受理目标判断 pad MISMATCH。pad 读值不代表灯亮或负载电流。 |
| ADC 读取异常／无新扫描 | API 错误或越范围优先为 ERROR；同 scan 即使回读正常也不能修复 ERROR。合法无新 scan 达 20 ms 为 STALE。scan 号失联后首个已知值仅建基线。 |
| 双 CAN 任一启动失败 | 不安装 CanIf 回调，LOCAL 仍可工作。 |
| 事件任一 setter 失败或队列未受理 | 不提交半组，饱和统计一次软件拒绝，不重发旧边沿。 |

## 5. 构建及观测

在隔离副本的仓库根运行。先将 PowerShell 变量 `$gitBash` 设置为本机已安装的 Git Bash 可执行文件路径：

```powershell
python -B tools/can_dbc_tools validate project/evb_body_demo/config/evb_body_demo.json
python -B tools/can_dbc_tools generate project/evb_body_demo/config/evb_body_demo.json
python -B tools/can_dbc_tools check project/evb_body_demo/config/evb_body_demo.json
python -B scripts/prj.py cfg evb_body_demo.config
python -B scripts/tkconfig/cfgc.py .config autoconfig.h
python -B scripts/prj.py check .config
mingw32-make prj "SHELL=$gitBash" PYTHON=python
python -B project/evb_body_demo/refresh_keil.py build
```

原生工程由真实 Make 源清单刷新，已复核生成字节与软件验收一致。在 Keil Rebuild `project/evb_body_demo/evb_body_demo.uvprojx`，目标输出为 `project/evb_body_demo/obj/evb_body_demo.hex`。不覆盖原 build。先以 `0x180/181/182` 观测本地输入和单色灯；以 `0x280/281/282` 观测 RGB、ADC 质量和双端口状态。该预设不启用 Console，串口静默不是判据。正式实板步骤和恢复须以当日获批镜像与验收记录为准。

完整产品入口、测试命令及源文件见[产品 README](../../project/evb_body_demo/README.md)及[便携测试说明](../../project/evb_body_demo/tests/README.md)。

## 附录：代码入口

- `main.c`：`body_demo_init`、`body_demo_run`。
- `comm.c`：`comm_rx_run`、`receive`、`refresh_rx`、`comm_tx_run`。
- `body_app.c`：`body_app_step`、S4 转换、许可和相位。
- `board_io.c`：`board_io_init`、`board_io_sample`、`board_io_apply`。
- `demo_signals.c`：周期 TX 发布及事件提交。
