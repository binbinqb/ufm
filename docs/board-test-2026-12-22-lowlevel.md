# CVM0146 EVB 底层整改第二阶段板测 · 2026-12-22

本次只测量和记录，不改业务策略。证据目录：

- 固件与构建：[outputs/evb-20261222-lowlevel-stage2/debug](../outputs/evb-20261222-lowlevel-stage2/debug/)
- 烧录、采集脚本、原始内存和 JSON：[outputs/evb-live-20261222-lowlevel-stage2](../outputs/evb-live-20261222-lowlevel-stage2/)

板子为隔离的 CVM0146 EVB（LED 模拟负载，无整车连接）。J-Link S/N 602717758，V9.70，VTref 4.956 V；COM4 115200；Kvaser Hybrid S/N 12167 的物理通道 0/1 分别接 CAN0/1，经典 CAN 500 kbit/s。

## 1. 固件、备份和恢复

- 本笔记录使用 [0@CVM0146.hex](../outputs/evb-20261222-lowlevel-stage2/debug/0@CVM0146.hex)，SHA-256 `F02F4ADD6A9106709719B0223E583B71DB55D8F4B71194916A73E68E9BF00DAE`。ArmClang V6.24，0 error、0 warning；MAP 的 Program Size：Code 216108，RO-data 13192，RW-data 2616，ZI-data 23032。
- 固件从独立工作副本按 [EVB 预设](../configs/cvm0146.config) 生成和完整重建；没有编译或清理原 EVB 的 `build/`。
- 烧录前用 J-Link 保存整片 [before-pflash.bin](../outputs/evb-live-20261222-lowlevel-stage2/before-pflash.bin)（1 MiB，SHA-256 `F7F0FADF957C5073E4BA69A078C133EBECD9CBC3FB7CAC4C81224215C264517D`）和 [before-dflash.bin](../outputs/evb-live-20261222-lowlevel-stage2/before-dflash.bin)（128 KiB，SHA-256 `27292338CFED21AEED29987BF261E7CC94B3A8AC22085774D49DA59D35045DA1`）。
- 烧录后读回 PFlash/DFlash。HEX 中 229644 个数据字节与 PFlash 读回逐字节一致；整片 PFlash 的 SHA-256 变为 `619D5911B1DE3EB6266E864CB79F13D2F46E787D43E92765DBAC5EA1A1BDFEBA`，与 `after-pflash.bin`、最后读回的 `final-pflash.bin` 一致。DFlash 在测试结束后仍与烧录前完全相同（`final-dflash.bin`）。
- 测试结束复位到本调试版，关闭 DBC 周期发送，停在 COM4 提示符。`final-state.log` 中两路 `pending=0`、`drop=0/0`、`off=0`、`status_error=0`、`tx_errors=0`；此时 `CANIF tx 0` 已执行。板上当前运行的是本批 EVB 调试固件，原内容只保存在上述 PFlash 备份中。若需回到原固件，应显式恢复备份。

## 2. 读取方法

[profile_cvm0146.h](../src/lib/sys/profile_cvm0146.h) 在启动时确认 DWT/CYCCNT 确实在走；六个场景读到的 `clock_hz` 均为 **120000000**。实际耗时的采样点是：

- 用 CVM0146 专用 J-Link 连接复位、运行，再从 COM4 读取提示符。
- 场景结束后改用通用 `Cortex-M4` 连接：`Halt → SaveBin → Go`。日志没有出现 `ResetTarget`，因此读内存没有复位固件。原始快照 `snap-*-ram.bin`、`snap-*-ports.bin`、`snap-*-stack.bin` 和 `snapshot-*.json` 均由 [live_stage2.py](../outputs/evb-live-20261222-lowlevel-stage2/live_stage2.py) 生成。
- `evb_health` 在 MAP 中为 `0x20001010`，204 字节；`comm_ports` 为 `0x1FFF0804`，每个通道 1000 字节；`comm_faults` 为 `0x20000CE4`。`live_stage2.py` 使用 32 位 Arm 布局读取，主循环每轮写、调试器只读。

栈水位的做法：C 启动会清零 ZI（含 0x2000E800～0x2000EFFF 的 2 KiB 栈），所以复位后直接填图样会被抹掉。这次先在 `main` 入口设硬件断点，命中后把整段栈填成 `0xCC`，清除断点再继续运行；场景后读回最低地址上被改写的字节。这个数从 `main` 入口起算，包含调试器 `Halt` 可能压入的现场，因此是**观测上限**，不是只属于业务代码的精确栈峰值；仍可看出剩余空间。`min_msp = 0x2000EF7C` 是循环测量点采到的最低 MSP，只表示采样点到栈顶的 132 B，不是整段栈水位。

## 3. 实时性测量

每个场景都从复位开始。表内为 `evb_health` 的累计最大值，单位 µs；`max_interval_ms` 为相邻主循环时间戳的最大无符号差（包含启动段）。

| 场景 | 操作 | max_interval_ms | loop | background | rx | control | tx | nvm |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 空载 | 双路 Kvaser 打开，观察 2 s，不注入 | 2 | 1390 | 689 | 44 | 117 | 496 | 444 |
| Shell 输出 | 复位后先 `CANIF tx 0`，再连续 15 次 `help`（共 18405 字节输出，1.66 s） | **109** | **108800** | **108604** | 44 | 117 | 496 | 444 |
| UDS 连续请求 | 2 s 内 0x7E0 连续发 TesterPresent；发出 3305 次，收 3303 条合法 `02 7E 00`，0 条异常 | 2 | 1390 | 689 | 149 | 165 | 540 | 444 |
| 双 CAN 近满载 | 2 s 内 CAN0/1 各发 8 字节 0x600/0x601；两路各接收 9003/9019 帧，均等于 EVB 的 `received`；约 4.3～4.5 k帧/s/路 | 2 | 1390 | 689 | 167 | 214 | 800 | 444 |
| `CANIF tx 0` 单独对照 | 仅发一条短命令，读其约 300 字节回复，然后等 1 s | 24 | 24897 | 24706 | 44 | 117 | 496 | 444 |
| `NVM read` | 复位后 `CANIF tx 0`，等待 0.3 s 发 `NVM read`，等 1 s | 25 | 24892 | 24700 | 44 | 117 | 496 | 444 |

解释：

- **控制台输出是已测到的最大单轮延迟来源。** 一条会输出统计信息的短命令就使 background 到 24.7 ms；15 条 `help` 使单轮 loop 到 108.8 ms，超过 20 ms 控制/采样节拍。对应时间窗口内 `control_runs` 只增加了与少量可推进轮次相同的次数，`comm_runs` 也低于空载；这是前台被同一段输出占住的表现。表中没有产品允许的最大延迟，所以这只能证明“有阻塞和量值”，不能代替 L04 的通过判定。
- UDS 连续请求达到了 3305 次、3303 条合法响应，`rx` 最大 149 µs、loop 最大仍为 1390 µs，`max_interval_ms=2`；批量推进的 UDS 在实际板上继续正常应答。最后两条没有逐帧归因，可能仍在抓取窗口之外，不能当作协议等价性的完整证明；主机有逐 Tick 对照。
- 双 CAN 注入达到每路约 4.3～4.5 k帧/s 的 8 字节标准帧，EVB 的 `received` 与成功入队数相同。`rx_peak` 为 4/4（队列容量 32），两个通道 `rx_drop=0`、`tx_drop=0`、`busy_max_ms=0`，loop 最大 1390 µs。这是本次负载实验的通过项；总线负载百分比没有用独立仪器测量，“近满载”由帧速率估算。
- `NVM read` 的 25 ms 与单独 `CANIF tx 0` 的 24 ms 基本相同，`nvm` 最大值仍为 444 µs，未观察到此读命令带来额外阻塞。**没有执行 NVM 写或擦除**，因此 Flash 写/擦除时的通信和时延仍未测量；DFlash 保持备份原样。
- 本批各场景 `comm_runs` / `control_runs` 持续增长（空载 27388/2150，UDS 20125/2135，双 CAN 12809/2266），但没有按任务窗口定义“按期完成”。未改看门狗条件，也没有用这些计数自动判定健康。

## 4. 队列和 CanIf 观测

| 场景 | rx_peak CAN0/1（容量 32） | rx CAN0/1 | rx_drop | tx_peak | tx_drop | busy_max_ms |
|---|---|---:|---:|---:|---:|---:|
| 空载 | 0/0 | 0/0 | 0/0 | 2/6 | 0/0 | 0/0 |
| UDS | 2/0 | 3305/0 | 0/0 | 3/6 | 0/0 | 0/0 |
| 双 CAN | 4/4 | 9003/9019 | 0/0 | 2/6 | 0/0 | 0/0 |

队列峰值只在真正接收/提交时更新，`tx_peak` 是软件队列已占用槽的峰值，不是驱动硬件邮箱。双 CAN 注入时 32 深接收队列最高只到 4，没有观察到丢弃或持续 BUSY。这个结果不能证明长时压力、中断重叠或极端积压下不会再满。

## 5. 正常启动和故障记录

- 空载、Shell、UDS、双 CAN 四个正常场景：`adc_start`、`can_start`、`i2c_start`、`comm_start` 全部 `active=false, occurrences=0`；`can_init_status = 0,0,0,0`；两路 `comm_faults[i].status_error` 和 `bus_off` 均为 `active=false, occurrences=0`；`adc_sample_fault` 和 `pwm_write_fault` 也都是 0。没有因开启测量记录而产生误报。
- 启动失败无法在不破坏板子的情况下可靠注入；正常启动已证明这些字段无误报，启动错误记录仍以主机回归为证据，不关闭 L06 的故障注入部分。
- **CAN0 Bus-Off 注入**通过把 CAN0 收发器的 STB 拉高进入待机完成，命令是 `GPIO CAN0_STB=1`；CAN1 保持正常，Kvaser 双通道总线打开。约 4 s 后读回：`comm_faults[0].bus_off` 的 `first_ms=645, last_ms=5118, recovered_ms=5119, occurrences=1005`，采样时 `active=false`。CAN0 的 `tx_drop` 从 0 到 181、`submitted=60`、`pending=0`、`busy_max_ms=1`；CanIf 的 `bus_off` 和 `status_error` 在那次快照上也为 false。恢复 `GPIO CAN0_STB=0` 并等 2 s 后再读，`occurrences=1025`、`last_ms=5218`、`recovered_ms=5219`、`tx_drop=186`、`submitted=221`。这些值说明：待机期间控制器反复重新进入/退出离线状态，不能只看某一毫秒的 `active` 判断“从未离线”；计数与恢复时刻更有信息。本实验证明了记录能捕获实际 Bus-Off 事件，但没有完成按产品规则的恢复/再发送验证。
- 先试过让 Kvaser 通道进入 `canDRIVER_SILENT` 注入离线；两次读回 `comm_faults` 都是 0，没有形成有效注入，因此**不算通过**，也不据此判断固件忽略离线。原始记录保留在 `busoff-console.log`。

## 6. 结论与仍未关闭项

| 项目 | 本次板测结果 |
|---|---|
| L04 执行时间统计 | DWT 自检 120 MHz，分段周期/微秒、最低 MSP、最大间隔、栈水量记法都已实板取得。双 CAN 近满载下 loop 1390 µs、rx_peak 4/32、无丢帧。Shell 输出 108.8 ms 的实测阻塞是关键风险；没有产品时限/预算，**L04 保持打开**。|
| L05 任务窗口和健康 | 只验证完成计数在增长；没有定义任务窗口、没有冻结任务注入、没有改变或验证看门狗策略。**保持打开**。|
| L06 故障记录 | 正常启动不误报；真实 CAN0 Bus-Off 被 `comm_faults` 的首次/最近/恢复时刻和次数捕获；ADC 采样组、PWM 写失败和启动失败仍只有主机注入证据。**部分证据，保持打开**。|
| L07/L08 | 本次观察到了 CAN0 故障时的 `tx_drop`、bus-off 记录和队列峰值；没有产品必需通道/忙时长策略、没有长稳或真实邮箱 ACK 记录。保持打开。|
| L09 | 未做 ADC 整组一致性注入。|

**产品对控制台输出的决定（2026-12-22）**：Shell 只用于调试，暂不要求修复其同步 UART 输出造成的 109 ms 前台阻塞；不要把这个调试版数值当作量产实时性判据。L04 仍保持打开，下一步须在关闭 Shell（以及不需要的调试输出）的产品配置下复测并给出允许的最大前台间隔。栈水位 1336 B / 2048 B（剩余约 712 B）包含调试器暂停影响，需在去掉调试器暂停或使用片上探针后复测才能作为最终余量。本次没有进行长时间稳定、掉电、真实负载保护或网络安全测试。
