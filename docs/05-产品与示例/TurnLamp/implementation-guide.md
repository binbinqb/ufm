# 转向灯验证产品 · 实现架构详解

本文讲的是当前工作树里**已经能编译、能跑主机测试**的转向灯产品，不是早期的设计提案。需求、诊断边界和台架验收条件仍以 [需求与状态机](turn-lamp.md)、[通信矩阵](turn-lamp-matrix.md) 和 [评审清单](turn-lamp-review.md) 为准；本文重点回答“代码怎么分层、每轮按什么顺序运行、数据什么时候从谁流到谁”。

一句话概括：

> 手写代码负责“怎么控制”，DBC 和应用信号配置经工具生成“怎么上报”；两边只在生成的 RTE 接口处相接，不互相直接改对方的内部状态。

## 1. 总体分层

为了不让一张图横向挤太多，这里分成“控制与反馈”和“上报”两张，都是自上而下看。

### 1.1 控制与反馈（手写部分）

```mermaid
flowchart TB
  KEYS["S2 / S3 / S4"] --> BTN["button.c<br/>20 ms 消抖"]
  BTN -->|request_t| TURN["turn_lamp.c<br/>模式 / 节拍 / 诊断"]
  POTS["POT1 / POT2"] --> HSD["hsd_sim.c<br/>两路采样与输出"]
  TURN -->|hsd_set| HSD
  HSD -->|hsd_channel| TURN
  HSD --> LED["LED_R / LED_G"]
```

按键只给出一次有效请求；模式、公共节拍和诊断由 `turn_lamp.c` 决定。`turn_lamp.c` 通过
`hsd_set()` 写输出命令，通过 `hsd_channel()` 读回实际命令状态、电压、有效性和新鲜度。
`hsd_sim.c` 再把命令落到 LED_R/LED_G，并用 POT1/POT2 的 ADC 模拟反馈。

### 1.2 上报（应用发布 + 生成通信链）

```mermaid
flowchart TB
  TURN["turn_lamp.c"] -->|模式 / 状态 / 诊断| SIGNALS["lamp_signals.c<br/>发布应用信号"]
  HSD["hsd_sim.c"] -->|输出 / 电压| SIGNALS
  SIGNALS -->|app_signal_write_*| RTE["generated/rte/app_signals.c<br/>静态 RTE 存储"]
  RTE -->|rte_prepare_can0_*| RTE_COMM["generated/rte_comm.c"]
  RTE_COMM -->|tryPack 回调| BIND["generated/dbc_binding_can0.c"]
  BIND -->|周期到期| DBC["src/mid/dbc/dbc_tx.c<br/>DbcComm"]
  DBC -->|send_frame| COMM["project/turn_lamp/comm.c"]
  COMM -->|canif_send_latest| CANIF["src/mid/canif/canif.c"]
  CANIF --> CAN0["CAN0 500 kbit/s<br/>0x182 / 0x183"]
```

第二张图按数据流从上往下看。实际调用方向是 DbcComm 周期到期后**回调** `dbc_binding_can0.c`
里的 `tryPack`，再由它调用 `rte_prepare_can0_*()` 和 cantools 的 pack；打包成功后 DbcComm
才调用 `comm.c` 的 `send_frame`。BUSY/OFFLINE 重试时也会重新打包，取的是当前 RTE 值。

两张图合起来对应三条主线：

1. **控制线**：按键请求 → 模式与节拍 → `hsd_set()` → LED。
2. **反馈线**：POT 采样 → 毫伏值和有效性 → 诊断/上报。
3. **上报线**：应用值 → 生成的 RTE → 生成的报文绑定 → DbcComm → CanIf → CAN0。

三条线只在两个边界交接：

- `turn_lamp.c` 和 `hsd_sim.c` 之间通过只读视图 `hsd_channel()` 与写入口 `hsd_set()` 交接。
- 手写应用和生成通信代码之间通过 `lamp_signals.c` 调用 `app_signal_write_*()` 交接。

## 2. 文件地图

### 2.1 手写产品代码

| 文件 | 职责 | 不负责什么 |
|---|---|---|
| [main.c](../../../project/turn_lamp/main.c) | 初始化顺序、前台主循环、失败隔离 | 不判断按键、不计算闪烁、不拼报文 |
| [button.c](../../../project/turn_lamp/button.c) / [button.h](../../../project/turn_lamp/button.h) | 三键独立消抖、稳定释放后才能再按、每次按下只产生一次请求 | 不知道当前模式，也不看灯 |
| [turn_lamp.c](../../../project/turn_lamp/turn_lamp.c) / [turn_lamp.h](../../../project/turn_lamp/turn_lamp.h) | 模式切换、正常/快闪公共节拍、每路诊断、只读状态接口 | 不直接读写 GPIO、ADC、CAN |
| [hsd_sim.c](../../../project/turn_lamp/hsd_sim.c) / [hsd_sim.h](../../../project/turn_lamp/hsd_sim.h) | 用 LED 与 ADC 模拟一颗双通道 HSD：输出命令、亮起时刻、采样、新鲜度 | 不区分左转/右转，只知道通道 1/2 |
| [lamp_signals.c](../../../project/turn_lamp/lamp_signals.c) / [lamp_signals.h](../../../project/turn_lamp/lamp_signals.h) | 把应用状态写入生成的 RTE | 不计算状态，不打包字节 |
| [comm.c](../../../project/turn_lamp/comm.c) / [comm.h](../../../project/turn_lamp/comm.h) | 调用生成的 DBC 绑定和 DbcComm，把结果接到 CanIf | 不再维护手写报文表、ID 或周期 |

### 2.2 生成代码（不要手改）

生成目录是 `project/turn_lamp/generated/`，由 [生成工具](../../../tools/can_dbc_tools/README.md) 根据 DBC 与 JSON 输入产生。

| 文件 | 在链路上的作用 |
|---|---|
| `generated/rte/app_signals.h/.c`、`rte_types.h`、`rte_internal.h` | 定义应用信号类型、静态 RTE 存储、`app_signal_read_*()` / `app_signal_write_*()` |
| `generated/rte_comm.h/.c` | 把 RTE 里的应用值整理成报文结构体字段；发送前在 `rte_prepare_can0_*()` 中检查范围 |
| `generated/dbc_generated_can0.h/.c` | cantools 生成的经典 CAN 打包/解包和信号范围检查 |
| `generated/dbc_binding_can0.h/.c` | 每个通道的 DbcComm 实例、打包回调、周期表、发送入口 |
| `generated/dbc_bindings.h/.c` | 汇总所有通道的初始化、使能、计时入口 |
| `generated/comm_signals.h/.c` | 旧的 `comm_service` 信号目录；当前产品的周期发送链**不使用**它 |

`generated/ulp/config.h` 是产品的编译配置头，不是生成器的输出；它来自产品预设，由工程刷新流程写到生成目录。

### 2.3 配置输入

| 文件 | 维护什么 |
|---|---|
| [turn_lamp.dbc](../../../project/turn_lamp/config/turn_lamp.dbc) | 报文 ID、发送节点、DLC、位布局、缩放、DBC 枚举标签、周期属性 `GenMsgCycleTime` |
| [signals.json](../../../project/turn_lamp/config/signals.json) | 9 个应用信号的类型、默认值、枚举成员及顺序、状态存储方式 |
| [bindings.json](../../../project/turn_lamp/config/bindings.json) | 应用信号到 (通道, 报文, DBC 信号) 的一一映射；电压和布尔量的 `raw` 设置 |
| [turn_lamp.json](../../../project/turn_lamp/config/turn_lamp.json) | 输出目录、应用绑定文件、启用的 CAN 通道和 DBC 节点 |

### 2.4 共用板级与通信基础设施

| 文件 | 职责 |
|---|---|
| [board_cfg.c](../../../src/boards/cvm0146_evb/board_cfg.c) / [board_cfg.h](../../../src/boards/cvm0146_evb/board_cfg.h) | 共用引脚声明、ADC0/ADC1 通道表、`board_adc0_init()` / `board_adc1_init()`、`evb_can_init()`、参考电压 |
| [canif.c](../../../src/mid/canif/canif.c) | 软件收发队列、`canif_send_latest()` 同 ID 周期帧覆盖、CanIf 状态处理 |
| [dbc_comm.c](../../../src/mid/dbc/dbc_comm.c)、[dbc_tx.c](../../../src/mid/dbc/dbc_tx.c)、[dbc_rx.c](../../../src/mid/dbc/dbc_rx.c) | 与产品无关的 DBC 周期发送、重试、接收校验和有效性 |

产品选择、生成和工程清单分别在 [src/Makefile](../../../src/Makefile)、[根 Makefile](../../../Makefile)、[scripts/prj.py](../../../scripts/prj.py) 与 [turn_lamp.uvprojx](../../../project/turn_lamp/turn_lamp.uvprojx) 中接入。

## 3. 启动和主循环

### 3.1 启动顺序

[main.c](../../../project/turn_lamp/main.c) 的初始化顺序是固定的：

1. `sys_init()`：系统时钟、基础外设。
2. `hsd_init()`：先把 `LED_R`、`LED_G` 置灭；分别初始化 ADC0、ADC1，并按名字 `AN_POT_1`、`AN_POT_2` 找到自己的扫描通道。任一路 ADC 失败只让该路 `rank = -1`，不会阻止另一路。
3. `app_signal_init()`：清零生成的 RTE 存储，把两路电压默认值设为 `65535`（无效码）。
4. `evb_can_init()`：由板级把 CAN0 配成 500 kbit/s 并拉低 STB；有错误返回非零。
5. 只有 CAN 初始化成功，才调用 `comm_init()`：安装 CanIf 端口，初始化生成的全部 DBC 通道，再调用 `dbc_bind_enable_tx(DBCCOMM_NODE_0, true)` 使能发送。

**CAN 失败不阻塞本地功能**：`connected` 为假时主循环跳过 `comm_rx_run()` / `comm_tx_run()`，但 `hsd_update()`、按键、`turn_step()` 和 `lamp_signals_publish()` 仍然照常执行。

### 3.2 主循环每轮做什么

伪代码如下，顺序就是 [main.c](../../../project/turn_lamp/main.c) 中的顺序：

```c
for (;;) {
    sys_update();
    取 now 和 elapsed = now - 上一次now;

    if (connected)
        comm_rx_run(elapsed);       /* 状态检查 + 分发已有 RX 队列；本产品没有 RX 路由 */

    if (elapsed > 0) {
        hsd_update(now);            /* 采样、判断新鲜度 */
        request = button_step(now, gpio_get_fast(S2), gpio_get_fast(S3), gpio_get_fast(S4));
        turn_step(now, request);    /* 先诊断，再切模式，再更新亮灭输出 */
        lamp_signals_publish();     /* 把这一轮的最新状态写入 RTE */
    }

    if (connected)
        comm_tx_run(elapsed);       /* DbcComm 推进计时；CanIf 把队列送到驱动 */
    sys_feed();
}
```

几个看似细节、实际决定正确性的点：

- **只有 `elapsed > 0` 才更新本地逻辑。** 同一毫秒内如果主循环又转了一圈，不会重复采样、重复消抖计时，也不会把诊断时间重复累加。
- **采样在诊断之前。** `turn_step()` 读到的是本轮的反馈；点亮动作发生在诊断之后，所以“刚决定点亮”的命令不会用来解释点亮前的电压。
- **发布在发送之前。** `comm_tx_run()` 到期打包时读到的是本轮刚写好的 RTE 值；因此 CAN 上看到的是当前快照，不是上一轮缓存。
- **`elapsed == 0` 仍要服务收发。** `comm_rx_run()` 即使不推进计时也会处理已经入队的接收帧；`comm_tx_run()` 即使不推进 DbcComm 计时也会调用 `canif_tx_run()`，让已经入队的帧继续出队。
- **本产品只发送、不配置接收。** `canif_init(&port, 1, NULL, 0)` 没有接收路由，也没有 RX 报文；`comm_rx_run()` 仍保留，是为了遵守所有产品共用的前台调用形状，不会凭空造接收帧。
- **单前台、静态分配。** 所有状态都是文件内静态变量或静态结构体；顺序执行保证同一轮看到一致的一组值，没有动态内存、独立通信线程或第二套调度器。

## 4. 按键：从电平到一个请求

[button.c](../../../project/turn_lamp/button.c) 对 S2、S3、S4 各保存一份消抖状态：当前原始值、变化时刻、是否已经完成一次稳定释放。规则是：

1. 原始电平变化时重新计时，20 ms 内不产生请求。
2. **必须先稳定释放过一次**，上电时按住不放不会触发；之后要再按，也要先稳定释放 20 ms 以上。
3. 稳定按下满 20 ms，只在这一轮产生一次请求；继续按住不会连发。
4. 三个键都更新完状态后再仲裁：S4 优先返回 `TOGGLE_HAZARD`；S2 与 S3 同轮按下时返回 `NO_REQUEST`（保持原模式）；否则返回左或右。

`button.c` 不自己改灯，它只输出四种 `request_t` 之一；真正消费请求的是 `turn_step()`。

## 5. 模拟 HSD：输出与反馈放在同一个通道里

[hsd_sim.c](../../../project/turn_lamp/hsd_sim.c) 模拟“使能输出 + 电压反馈”成对的 HSD 通道。产品层的左右到通道的对应关系在 [turn_lamp.c](../../../project/turn_lamp/turn_lamp.c) 的 `lamp_channel()` 中：

| 产品侧 | 模拟 HSD 通道 | 输出 | 反馈输入 |
|---|---|---|---|
| `LEFT_LAMP`（左转） | `HSD_CH1` | `LED_R`（PD01，低有效） | `AN_POT_1`（ADC0，AIN12） |
| `RIGHT_LAMP`（右转） | `HSD_CH2` | `LED_G`（PD03，低有效） | `AN_POT_2`（ADC1，AIN02） |

`hsd_sim.c` 本身不认识“左转”与“右转”；换引脚或 ADC 时，产品代码只通过通道号和一个物理资源配对点连接。

### 5.1 输出命令

- `hsd_init()` 先把两个 LED 置灭，之后才允许控制。
- `hsd_set(channel, on, now)`：越界或未就绪返回 `false`；如果命令和 `on` 相同，直接返回成功，**不重置** `on_since`；真的发生灭→亮时记录 `on_since = now`；先写引脚，再记录状态。
- `hsd_channel(channel)` 返回 `const hsd_channel_t *`，只读；`turn_lamp.c` 和 `lamp_signals.c` 都通过它看“灯是否真的被命令为亮”“亮起多久”“最近样本是多少”“是否有效”。
- 输出状态 `on` 是**软件成功下发的命令**，不是 GPIO 回读。POT 模拟电压也无法证明真实负载通电。

### 5.2 采样、有效性和新鲜度

`hsd_update(now)` 每次调用都做两件事：

1. **检查旧样本是否过期**：先把本路 `fresh` 清为 `false`；若 `now - sampled_at > 20 ms`，标 `valid = false`；再令 `interrupted = !valid`。这样即使这一刻没有读到新 ADC 批次，也会在采样不足时及时失效，不会把上次电压一直当当前值。
2. **每 10 ms 尝试取一次新样本**：距 `last_read` 不足 10 ms 直接返回。到期后先请求 ADC 的 DMA 扫描计数，再用同一计数判断是否真的有新一批数据：
   - 获取扫描计数失败 → `valid = false`；读取原始值越界 → `valid = false`。
   - 扫描计数与上次相同 → 不更新，不置 `fresh`；电压数值碰巧一样也仍可能是新样本，但这里只认扫描计数。
   - 扫描计数变化且原始值在 `0..4095` 内 → 用 `(raw × 5000 + 2048) / 4096` 四舍五入到最近毫伏，记录 `mv`、`sampled_at = now`、`valid = true`、`fresh = true`。

因此：

- `valid` 表示“最近样本在规定时间内且读取成功”；它不是“电压正常”。
- `fresh` 表示“这一轮 `hsd_update()` 恰好拿到一批新样本”，只有一轮有效，不能重复拿去推进诊断。
- `interrupted` 是在本轮更新开始前对 `valid` 取反留下的标记，用来让诊断知道“旧数据已超时，现在恢复的可能是新的一段”。
- `mv` 是整数毫伏，不是旧 EVB 的千分比；电压换算只在这里做一次。
- 参考电压 `EVB_ADC_VREF` 定义在共用板级的 [board_cfg.h](../../../src/boards/cvm0146_evb/board_cfg.h)，默认 5.0 V，对应 `raw × 5000 / 4096`。

### 5.3 LED 不能被系统灯服务抢写

系统服务原本会通过 `led_init()` / `led_update()` 写 `LED_SYS`、`LED_ERR`。转向灯产品把 `LED_R`、`LED_G` 当作两路 HSD 输出，因此 [hsd_sim.c](../../../project/turn_lamp/hsd_sim.c) 提供了空的 `led_hwSetStatus()`，覆盖底层 LED 指示输出；这样系统心跳或错误指示不会在和 HSD 控制同一组引脚上产生第二个写入者。这是连接层面的约束，不是运行时加锁。

## 6. 模式、公共节拍与输出

[turn_lamp.c](../../../project/turn_lamp/turn_lamp.c) 只有：一个当前模式 `mode`、一个周期起点 `cycle_start`、一个周期长度 `period`、每路一份诊断状态 `lamps[LAMP_COUNT]`。模式枚举是 `TURN_OFF → TURN_LEFT → TURN_RIGHT → TURN_HAZARD`，分别对应数值 0..3。

### 6.1 请求如何改模式

下图只画一次“20 ms 消抖并确认释放后”的有效请求；`NO_REQUEST` 不改变状态，省略。

```mermaid
stateDiagram-v2
    [*] --> TURN_OFF
    TURN_OFF --> TURN_LEFT: S2
    TURN_OFF --> TURN_RIGHT: S3
    TURN_OFF --> TURN_HAZARD: S4
    TURN_LEFT --> TURN_OFF: S2
    TURN_LEFT --> TURN_RIGHT: S3
    TURN_LEFT --> TURN_HAZARD: S4
    TURN_RIGHT --> TURN_OFF: S3
    TURN_RIGHT --> TURN_LEFT: S2
    TURN_RIGHT --> TURN_HAZARD: S4
    TURN_HAZARD --> TURN_OFF: S4
    note right of TURN_HAZARD : S2 / S3 忽略且不排队
```

| 当前模式 | 左转请求 | 右转请求 | S4 双闪请求 | 无请求 |
|---|---|---|---|---|
| 关闭 | 左转 | 右转 | 双闪 | 关闭 |
| 左转 | 关闭 | 右转 | 双闪 | 左转 |
| 右转 | 左转 | 关闭 | 双闪 | 右转 |
| 双闪 | 双闪（忽略） | 双闪（忽略） | 关闭 | 双闪 |

- 再按一次同一个方向键是关闭；按另一个方向键是立即换向。
- 进入双闪后方向键请求被忽略，而且不会记下来等退出双闪后补发。
- 模式改变的那一轮，`cycle_start` 重置为 `now`，`period` 重新按所选路的诊断结论计算。
- 换模式时清候选计时；不再被选中的路整份诊断清零，仍被选中的路（例如左转切双闪时的左路）保留已确认结果，但候选时间清掉。

### 6.2 亮灭节拍

`turn_step(now, request)` 每一轮按这个顺序执行：

1. 在当前模式下先诊断两路（只有被选中、亮着且拿到新样本的路会推进）。
2. 根据请求算出下一模式并处理清零规则。
3. 用 `elapsed = now - cycle_start` 判断当前是亮段还是灭段：
   - `elapsed < period / 2` 为亮；否则为灭。
   - 正常周期 800 ms（亮 400、灭 400）；快闪周期 400 ms（亮 200、灭 200）。
   - 若已经跨过周期边界：先减掉旧周期，再按最新诊断重新取周期，对 `period` 取余，反推 `cycle_start = now - elapsed`。只算“现在应该是什么相位”，不循环补跑错过的翻转。
4. 先遍历两路：不需要亮（灭段，或没被选中）就调用 `hsd_set(..., false)`；成功后清 `settled` 和候选时间，但保留已确认结果。如果关闭旧路失败，`turn_step()` 直接返回，不会继续把另一路点亮。
5. 若当前是亮段，再遍历被选中的路并调用 `hsd_set(..., true)`。

“换速”的时机是周期边界：确认故障后 `lamp_status()` 立即变成故障，但现周期不会中途改变长度；逻辑在下一周期用新周期计算相位，所以只在实际到达亮段时按新速度闪烁。同一颗公共节拍同时驱动左右，保证双闪同步。`left/right` 的具体亮灭由上一步的 `hsd_set` 决定，模式本身不直接写引脚。

## 7. 两路诊断：独立结论，独立有效位

每路一份 `diagnosis_t`，字段含义是：

| 字段 | 含义 |
|---|---|
| `result` | 已确认结论：`UNKNOWN`（未判定）、`HEALTHY`、`FAULT` |
| `candidate` | 当前正在等待确认的目标结论 |
| `since` | 候选目标第一次被观察到的时间 |
| `settled` | 本次亮段是否已经过了 20 ms 稳定期并见过第一笔新样本 |

诊断只在被选中时运行；未选中时整份记录清零。

### 7.1 一次亮段内怎么推进

- 亮起后不满 20 ms，或灯实际不在亮（`on == false`）：清 `settled`、清 `candidate`，保留 `result`，返回。
- 采样无效或本轮 `interrupted`：清 `candidate`；如果旧结论是 `HEALTHY`，退回 `UNKNOWN`；旧结论是 `FAULT` 或 `UNKNOWN` 时保留。
- 20 ms 后只有 `fresh == true` 的新样本才能往下走。本亮段见到的**第一笔**新样本只把 `settled` 置真并返回，不直接从这一笔开始计“已持续 100 ms”——因为这笔 DMA 数据可能来自稳定期之前。
- 从后续新样本开始计算目标：
  - 默认目标是 `HEALTHY`。
  - `mv < 1000` 时目标是 `FAULT`。
  - 已经确认 `FAULT` 时，`mv <= 1200` 仍然维持目标 `FAULT`；要恢复必须 `mv > 1200`。
  - 若目标和当前 `result` 一样，清候选，等待下一个新样本。
  - 若目标和当前候选不同，把候选设为目标，`since = now`，**从这一点开始计时**。
  - 候选和当前目标一致且 `now - since >= 100 ms`，才把 `result` 提交为候选结论并清候选。
- 灭灯段、模式切走后、读取失败或样本超过 20 ms 超时都会打断候选，不能把两段亮灯的时间合并凑满 100 ms。旧 `FAULT` 不会因为 `mv` 降到 1200 或以下就自动恢复；旧 `HEALTHY` 在采样失效时会退回 `UNKNOWN`。

### 7.2 对外两个只读问题

| 接口 | 回答的问题 | 现在的规则 |
|---|---|---|
| `lamp_status(side)` | 上报用的状态值是什么？ | 未选中 → `LAMP_OFF`；已确认故障 → `LAMP_FAULT`（即使采样此刻无效也保留）；没有故障但采样无效 → `LAMP_INVALID`；否则 → `LAMP_ON` |
| `lamp_diagnosed(side)` | 本次选中是否已有结论且采样仍有效？ | `hsd_channel()->valid` 且 `result != UNKNOWN` |

这里有两个容易误解的命名：

- `LAMP_ON` **不是“此刻正在亮”**。它表示“该路被选中、没有确认故障、采样有效”。实际相位亮灭看在 `hsd_channel()->on` 和 `hsd_update()` 的节拍，CAN 中另外用 `LeftOutput` / `RightOutput` 表达。
- 已确认的 `FAULT` 在采样失效时仍然上报 `LAMP_FAULT`，但 `lamp_diagnosed()` 会返回 `false`，对应 CAN 的诊断有效位为 0。这就是“已知故障维持、当前证据是否有效另报”的区分。

## 8. 从应用状态到 CAN 报文

### 8.1 应用信号发布

[lamp_signals.c](../../../project/turn_lamp/lamp_signals.c) 在每一轮 `turn_step()` 之后写入 9 个应用信号：

| 应用信号 | 写入来源 | 类型 / 说明 |
|---|---|---|
| `turn_mode` | `turn_mode()` | 枚举 OFF / LEFT / RIGHT / HAZARD |
| `left_status`、`right_status` | `lamp_status()` | 枚举 OFF / ON / FAULT / INVALID |
| `left_output`、`right_output` | `hsd_channel()->on` | `uint8_t`，0/1 |
| `left_diag_valid`、`right_diag_valid` | `lamp_diagnosed()` | `uint8_t`，0/1 |
| `left_voltage_mv`、`right_voltage_mv` | `hsd_channel()->mv` | `uint16_t` 毫伏；`valid == false` 或 `mv > 5000` 时写 `65535` |

几个发布规则：

- 即使灯灭、没有选中、还没产生结论，也照常写状态和电压；电压在采样有效时即使为 0 也写 0，无效时才写 `0xFFFF`。
- 电压发布看的是 `hsd_channel_t` 的 `valid` 和 `mv`，没有另外复制一套历史电压。
- `lamp_signals.c` 的枚举转换目前是数值强转：`TURN_*` 与生成的 `APP_TURN_MODE_*` 都按 0..3 排列，`LAMP_*` 与 `RTE_LAMP_STATE_*` 都按 0..3 排列。**如果只改 [turn_lamp.h](../../../project/turn_lamp/turn_lamp.h) 或只改 [signals.json](../../../project/turn_lamp/config/signals.json) 里的枚举顺序，编译器不会报错，但值会对错。** 后来改枚举时必须在同一批改动里同步这个转换及主机测试。
- 当前所有应用信号在 [signals.json](../../../project/turn_lamp/config/signals.json) 中都是 `"status": "valid"`：写接口只检查/保存值，不维护发送时间戳；生成 RTE 的读取接口对这种情况只有 `valid` 有意义。`app_signal_tick()` 在这个产品中没有被依赖。
- `app_signal_write_*()` 成功只表示本地的 RTE 存储已经更新，不代表已经交给 CanIf，更不代表上了总线。

### 8.2 报文与字节

两条报文都来自 [turn_lamp.dbc](../../../project/turn_lamp/config/turn_lamp.dbc)，节点 `TurnLamp` 是发送者，`Tester` 是接收者。

| 报文 | ID | 周期 | DLC | 内容 |
|---|---:|---:|---:|---|
| `TurnLampStatus` | 0x182 | 100 ms | 8 | Byte0：LeftStatus[1:0]、RightStatus[3:2]、TurnMode[5:4]；Byte1：LeftOutput[0]、RightOutput[1]、LeftDiagValid[2]、RightDiagValid[3]；其余位为 0 |
| `TurnLampVoltage` | 0x183 | 50 ms | 8 | Byte0..1 LeftVoltage 小端；Byte2..3 RightVoltage 小端；单位 mV，`0xFFFF` 无效；其余位为 0 |

- 周期由 DBC 的 `GenMsgCycleTime` 属性提供，再进入生成绑定；应用层没有 100/50 的定时器副本。
- 两帧都符合“全帧先清零、未定义位发零”的约定；打包失败不会发出半帧。
- `0x182`、`0x183` 是为了避开原 EVB 的 `0x180`、`0x181` 选的候选 ID，**接入真实总线前仍要核对同网占用**。

### 8.3 一次打包到底走了什么

以 `TurnLampStatus` 到期为例：

1. [main.c](../../../project/turn_lamp/main.c) 的 `comm_tx_run(elapsed)` 调用 `dbc_bind_tx_elapsed(elapsed)`。
2. `dbc_bind_tx_elapsed()`（`generated/dbc_bindings.c`）转到 `DbcComm_RunTx(&dbc_can0, elapsed)`。
3. DbcComm 为每条 TX 报文维护 `phaseMs` / `pending` / `retryMs`。到期时调用 `dbc_binding_can0.c` 中该报文的 `tryPack` 回调。
4. `tryPack` 复制上一次的报文结构快照，再调用 [rte_comm.c](../../../project/turn_lamp/generated/rte_comm.c) 的 `rte_prepare_can0_turn_lamp_status(&snapshot)`。`rte_prepare` 从静态 `rte_store` 读本轮的应用值，按 `signals.json` 的枚举顺序和范围规则填字段。
5. [dbc_generated_can0.c](../../../project/turn_lamp/generated/dbc_generated_can0.c) 的 pack 函数把结构体按 DBC 位布局写入 8 字节数据；`tryPack` 填报文 ID、DLC、标准帧标记。
6. DbcComm 把通过打包的帧交给 `comm.c` 提供的 `send_frame` 回调。`comm.c` 对有周期发送的帧调用 `canif_send_latest(node, msg)`。
7. `comm_tx_run()` 最后调用 `canif_tx_run()`；CanIf 把软件队列中的帧交给 CAN0 驱动。

DbcComm 的重试规则是：`CANIF` 返回 `ACCEPTED` 只是进入 CanIf 软件队列，DbcComm 认为已交接；返回 `BUSY` 等 10 ms 再试，`OFFLINE` 等 50 ms 再试。等待重试期间周期计时照样推进；每次重试都会重新执行 `tryPack`，所以拿到的是新的 RTE 快照，而不是 BUSY 之前的旧帧。打包失败计入 `packErrors`，不发半帧，也不再重试该次周期。

### 8.4 电压为什么用 `"raw": true`

电压的 DBC 定义有 `0.001 V` 的比例。普通浮点路径会把应用值除以比例、做浮点换算再转成原始整数；但这里需要精确保持 `0..5000` 的毫伏原值和 `0xFFFF` 这个保留码。因此 [bindings.json](../../../project/turn_lamp/config/bindings.json) 给两个电压信号设置了 `"raw": true`：

- 应用信号类型是 `uint16_t`，和 DBC 推导的原始存储类型一致。
- 生成的 `rte_prepare_can0_turn_lamp_voltage()` 直接读取 `rte_store` 的 `uint16_t` 值，交给 pack；不调用 `encode` 或 `dbc_encode_scaled()`。
- `"raw"` 只允许用于方向为 `out` 的整数信号；用在枚举、浮点、接收信号或类型不匹配时，生成器会报错。
- `left_output`、`right_output`、`left_diag_valid`、`right_diag_valid` 也用了 `"raw": true`。这样生成的发送准备代码直接接收 `uint8_t` 的 0/1，但仍在 `rte_prepare` 中检查“必须小于 2”，避免把 2 截成 0/1 发出去。

### 8.5 `comm.c` 为什么只有这么一点

现在 [comm.c](../../../project/turn_lamp/comm.c) 的职责只有：

- 用 `canif_channel_t port = {.bus = &can0, .channel = 0}` 声明本产品使用哪一个物理 CAN 端口。
- `comm_init()`：`canif_init(&port, 1, NULL, 0)` 建立 CanIf；`dbc_bind_init(send_frame, NULL)` 初始化生成的全部 DBC 通道；`dbc_bind_enable_tx(DBCCOMM_NODE_0, true)` 启用本通道发送。
- `send_frame()`：把 `DbcComm_TxResult` 和 `canif_tx_result_t` 的结果互相映射；`latest == true` 走 `canif_send_latest()`，否则走 `canif_send()`。
- `comm_rx_run(elapsed)`：`elapsed > 0` 时先 `canif_status_run()`，然后 `canif_rx_run()`。
- `comm_tx_run(elapsed)`：`elapsed > 0` 时先 `dbc_bind_tx_elapsed(elapsed)`，然后 `canif_tx_run()`。

它没有报文描述表、ID 常量、周期表、打包函数或第二套状态机；这些全部来自 DBC 输入和生成代码。旧的手写 `lamp_bus.c/.h` 已删除，工程清单和链接中也不再包含它。

## 9. 两路诊断状态与上报值的速查

| 选中？ | 已确认结论 | 采样有效 | `lamp_status` | `lamp_diagnosed` | CAN 状态值 | 诊断有效位 |
|---|---|---|---:|---:|---:|---:|
| 否 | 已清零 | 任意 | `OFF` | `false` | 0 | 0 |
| 是 | `FAULT` | 是 | `FAULT` | `true` | 2 | 1 |
| 是 | `FAULT` | 否 | `FAULT` | `false` | 2 | 0 |
| 是 | `HEALTHY` | 是 | `ON` | `true` | 1 | 1 |
| 是 | `UNKNOWN` | 是 | `ON` | `false` | 1 | 0 |
| 是 | `UNKNOWN` 或已退回 | 否 | `INVALID` | `false` | 3 | 0 |

表中的“CAN 状态值”对应 `LeftStatus` / `RightStatus` 的枚举编码；`TurnMode` 单独由模式写入，`LeftOutput` / `RightOutput` 单独由 `hsd_channel()->on` 写入，因此灯灭时依然可以报告选中模式、故障结论和诊断有效性。

## 10. 板级与构建边界

### 10.1 共用板级，互斥产品

- [board_cfg.c](../../../src/boards/cvm0146_evb/board_cfg.c) 负责两个产品都用到的板级资源：GPIO 声明（LED、按键、CAN STB、ADC 引脚）、ADC0/ADC1 通道表及初始化、CAN 初始化。ADC0 和 ADC1 拆成两个独立初始化入口，失败可以分别保留。
- 原 EVB 的 I²C、SPI/LIS、PWM 等仍留在 `src/tasks/cvm0146_evb/`，不进入转向灯构建。
- [src/Makefile](../../../src/Makefile) 只在选中 EVB 或转向灯时加入 `src/boards/cvm0146_evb/`；[src/mid/dbc/Makefile](../../../src/mid/dbc/Makefile) 在转向灯下不再额外加入旧的公共 generated 目录，避免混入原 EVB 的矩阵。
- 根 [Makefile](../../../Makefile) 在 `CONFIG_TASK_TURN_LAMP=y` 时把 `project/turn_lamp/` 的源文件加入工程；[project/turn_lamp/Makefile](../../../project/turn_lamp/Makefile) 列出 6 个手写 C 源文件和 `generated/` 入口。

### 10.2 配置和检查

产品预设是 [configs/turn_lamp.config](../../../configs/turn_lamp.config)。它选中 `CONFIG_TASK_TURN_LAMP=y`、GPIO、ADC0/ADC1（带 DMA）、CAN0、CANIF、DBC 和 UV5 工程生成；关闭原 EVB_RTE、UDS、ISO-TP、CAN1、NVM 等不需要的模块。CanIf 收发队列各 4。

[scripts/prj.py](../../../scripts/prj.py) 在产品配置阶段检查：

- 只能有一个任务，转向灯要求 CPU/GPIO/ADC0/ADC1/DMA/CAN0/CANIF/DBC，拒绝同时选 EVB 专用功能或旧矩阵；
- `.config` 与 `autoconfig.h` 的开关一致，队列大小是正整数且一致；
- `project/turn_lamp/generated/` 中预期文件存在，缺少就停止，不能退回旧公共矩阵。

### 10.3 生成和 Keil 工程

修改 [turn_lamp.dbc](../../../project/turn_lamp/config/turn_lamp.dbc)、[signals.json](../../../project/turn_lamp/config/signals.json) 或 [bindings.json](../../../project/turn_lamp/config/bindings.json) 后，在仓库根运行：

```text
python tools/can_dbc_tools generate project/turn_lamp/config/turn_lamp.json
```

生成的 `Makefile` 子清单告诉构建系统要编入哪些 C 文件；[turn_lamp.uvprojx](../../../project/turn_lamp/turn_lamp.uvprojx) 里同样列出这些文件，并包含 `generated`、`generated/rte` 等头文件目录。`generated/ulp/config.h` 不手改；它由产品预设经 `refresh_keil.py` 从隔离构建的配置头同步，脚本只更新工程引用和配置头，保留个人调试设置。

## 11. 一次左转从按下到 CAN 的完整时序

以下时间是一次示意，假设上电后采样已经稳定、通信正常：

1. `t = 0`：S2 原始电平变为“按下”。消抖状态记录变化，这一轮不产生请求。
2. `t = 20 ms`：`button_step()` 认为稳定按下，返回 `REQUEST_LEFT`。
3. 同一轮 `turn_step(now, REQUEST_LEFT)`：先按旧模式（关闭）诊断；然后模式变为 `TURN_LEFT`，`cycle_start = now`，周期取 800 ms；亮段开始，`hsd_set(HSD_CH1, true, now)` 点亮左灯并记录 `on_since`，右灯保持灭。
4. 紧接着 `lamp_signals_publish()`：`turn_mode = LEFT`，左状态在采样有效时是 `ON`；`left_output = 1`、`right_output = 0`；`left_diag_valid` 此时仍为 0，因为还没有确认结论。左电压照常发布最新毫伏值。
5. 下一轮 `comm_tx_run()` 中，如果 `TurnLampStatus` 的 100 ms 周期刚好到期，就用第 4 步的值打包。否则 CAN 继续按自己的周期走，不会因为按键额外补发。
6. 左灯亮后前 20 ms 不推进低电压判断。20 ms 后，第一笔新 ADC 样本只建立 `settled`；从后续新样本开始，如果电压连续低于 1000 mV，候选从第一次观察时计时，到 `now - since >= 100 ms` 时才提交 `FAULT`。
7. 提交 `FAULT` 后，下一次发布的 `left_status = FAULT`，左诊断有效位置 1；本个 800 ms 周期走完后，下一周期按 400 ms 快闪。若右路同时选中（双闪），右路也共享 400 ms 的公共节拍，但右路自己的状态和诊断结论不变。
8. 如果 S2 在左转时再次稳定按下，`next_mode()` 返回 `TURN_OFF`：左灯立即灭、模式回 OFF、双路诊断清零；CAN 在下一个周期点报告全部关闭。

## 12. 关键不变量与常见改动入口

### 12.1 必须一直保持的约定

- 应用逻辑只在 `elapsed > 0` 时走一次；时间不推进不能重复推进诊断计时。
- 低电压故障与恢复确认只在实际选中、实际亮着、过了 20 ms 稳定期并且有新样本时推进；`fresh` 一轮消费，超时样本不能冒充新样本。
- 模式、瞬时输出、诊断结论是三个不同维度；CAN 永远报告最近一次发布的两路完整状态，不只报“当前亮着的那一路”。
- 双闪两路共享一个周期变量；快闪条件取所选两路的故障并集。
- 打包一定从当前 RTE 快照生成；不发半帧，重试要重新打包，应用不因 CAN 失败停止本地控制。
- 共用板级只保留一份；同一份源码清单同时服务于 Makefile 和 Keil 工程，不手写第二套文件列表。

### 12.2 要改某个行为时改哪里

| 想改什么 | 改哪里 | 还要同步什么 |
|---|---|---|
| 正常/快闪周期、稳定期、确认时间 | [turn_lamp.c](../../../project/turn_lamp/turn_lamp.c) 顶部 `NORMAL_MS`、`FAST_MS`、`SETTLE_MS`、`CONFIRM_MS` | 需求文档和状态机主机测试 |
| 低压/恢复阈值、诊断候选规则 | [turn_lamp.c](../../../project/turn_lamp/turn_lamp.c) 的 `diagnose()` | 主机向量；不能把候选时间改成不依赖新样本 |
| 按键消抖时间、同轮仲裁 | [button.c](../../../project/turn_lamp/button.c)、模式表在 [turn_lamp.c](../../../project/turn_lamp/turn_lamp.c) 的 `next_mode()` | `test_button.c` |
| 引脚、LED 极性、ADC 通道、参考电压 | [board_cfg.c](../../../src/boards/cvm0146_evb/board_cfg.c) / [board_cfg.h](../../../src/boards/cvm0146_evb/board_cfg.h) | 板级评审、真实板测量 |
| 采样周期、样本最大年龄、毫伏换算 | [hsd_sim.c](../../../project/turn_lamp/hsd_sim.c) | 采样新鲜度测试与 ADC 驱动核对 |
| 报文 ID、位布局、周期、枚举标签 | [turn_lamp.dbc](../../../project/turn_lamp/config/turn_lamp.dbc) | 重新生成并检查生成目录；[转向灯矩阵](turn-lamp-matrix.md)、接收端 DBC |
| 应用信号类型、默认值、枚举顺序 | [signals.json](../../../project/turn_lamp/config/signals.json) | 重新生成；若改枚举顺序，还要改 [turn_lamp.h](../../../project/turn_lamp/turn_lamp.h) 和 [lamp_signals.c](../../../project/turn_lamp/lamp_signals.c) 的数值转换 |
| 应用信号映射、`raw` 设置 | [bindings.json](../../../project/turn_lamp/config/bindings.json) | 重新生成；生成器会检查方向、类型和范围 |
| CAN 端口、CanIf 队列、节点初始化 | [comm.c](../../../project/turn_lamp/comm.c)、[turn_lamp.config](../../../configs/turn_lamp.config)、[board_cfg.c](../../../src/boards/cvm0146_evb/board_cfg.c) | 配置检查与 CanIf/CanIf 队列测试 |

### 12.3 为什么不做第二套手写通信栈

这套结构把三类变化分开：

- **业务规则变化**（阈值、按键行为、闪烁）只落在 `turn_lamp.c`、`button.c`；
- **物理资源变化**（引脚、ADC、CAN 速率）落在板级 `board_cfg.c` 和产品配置；
- **线格式变化**（ID、周期、字节布局、信号映射）落在 DBC、`signals.json`、`bindings.json` 和生成目录。

应用只认识 `app_signal_write_*()` 这样的稳定接口，不知道 DBC 的字节顺序、cantools pack 或 CanIf 结果码；反过来，生成绑定只从 RTE 取值，不反向调用业务状态机。这样避免了两份报文表、两个写 LED 的人、两套周期计时和手改生成文件。

## 13. 验证状态和仍未证明的边界

本文对应的实现按主机、目标编译、实物三层分开看：

- **主机测试**：`python project/turn_lamp/tests/run_host_tests.py`。`test_button.c` 验证按键与模式切换；`test_bus.c` 链接真实 `lamp_signals.c`、`comm.c`、生成 RTE、生成 DBC 绑定、DbcComm 和 `dbc_tx.c`，只替换 HSD 与 CanIf，逐帧核对 0x182/0x183 的字节、100/50 ms 周期、BUSY 后 10 ms 重试取最新值、以及 `0xFFFF` 无效电压。测试文件在 [project/turn_lamp/tests/](../../../project/turn_lamp/tests)。
- **生成一致性**：[tools/can_dbc_tools/tests/test_tool.py](../../../tools/can_dbc_tools/tests/test_tool.py) 有一个回归用例重新渲染转向灯产品并和 checked-in 的 `generated/` 逐字节比较，同时验证 `raw` 类型的非法配置会被拒绝。完整工具测试和构建脚本测试已跑过；原 EVB 的主机启动回归也覆盖了板级头文件路径的调整。
- **目标编译**：Keil 隔离副本和正式工程均完成过全量 Rebuild，结果 0 error、0 warning；原 EVB 产品也在隔离副本单独编译过。目标编译只证明代码和链接正确，不证明电气行为。
- **尚未验证**：实板下载、J-Link 调试、LED 极性/亮度、ADC DMA 的实际扫描周期与批次一致性、POT 输入精度、真实 CAN 物理层和总线负载下周期偏差都还没有作为本文的通过项。`hsd_sim` 只是用 LED 和电位计模拟电压反馈，不能证明真实 HSD 的负载电流、短路保护或热关断。
- **仍待台架确认**：0x182/0x183 是两个候选 ID，需确认总线上没有其它节点占用，并让接收端使用同一份 DBC；真实 HSD 替换时，只应重做设备适配层（输出/反馈接口与保护），模式、按键和公共节拍逻辑可以保留。

## 14. 继续阅读

- [产品 README](../../../project/turn_lamp/README.md)：打开工程、生成、主机测试的最短路径。
- [需求与状态机](turn-lamp.md)：F1–F6 需求、诊断时间预算、验收向量。
- [通信矩阵](turn-lamp-matrix.md)：位布局和收发语义。
- [评审与验收](turn-lamp-review.md)：哪些结论有证据、哪些仍需台架。
- [生成器 README](../../../tools/can_dbc_tools/README.md)：应用信号模型、`raw`、生成物清单。
