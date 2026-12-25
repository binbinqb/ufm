# CanSM / CanNm / ComM（轻量）设计

> 2026-12-25（二轮审查修订：补充 RX 门控/启动回滚/CanNm 时间基准与通道门控/`send_latest`/BUS_OFF 停用/产品启动门闸/离线统计口径）。**状态：设计目标，尚未实现**——无代码改动；无 Host、目标构建或实板证据（见 §6）。
> **适用性：** 这是早期整组模块设计目标及当时证据表。后来 A0/A1/A2 的已实现软件子集以各自独立设计、验收为准；本版 CanNm B 尚未实现，物理停止/恢复资格仍不能从 A1/A2 软件推导。
> 三个模块划分沿用行业常用的 `CanSM / CanNm / ComM` 命名，仅取职责边界，接口为 UFM 自有（见附录 B）。

## 1. 定位与边界

三个模块回答三个不同的问题，互不重叠：

- **ComM（轻量）**：谁在要求通信。
- **CanSM**：这一个 CAN 通道的控制器与收发器，现在能不能在总线上通信。
- **CanNm**：这个网络现在要不要保持、什么时候可以睡。

```text
       APP              UDS              PowerMgr（产品策略）
        │                │                    │
        └────────────────┴────────────────────┘
                         │ com_m_request(user, channel, want)
                         ▼
                  ┌─────────────┐
                  │ ComM (轻量) │   用户请求位图 + 通道请求合成
                  └──┬───────┬──┘
        通道请求      │       │      网络请求
                      ▼       ▼
              ┌──────────┐  ┌──────────┐
              │  CanSM   │  │  CanNm   │   两者之间无直接调用
              └────┬─────┘  └────┬─────┘
        cantrcv_*  │             │ canif_send / NM 路由回调
                   ▼             ▼
              ┌──────────┐  ┌──────────┐
              │ CanTrcv  │  │  CanIf   │
              └──────────┘  └────┬─────┘
                                 ▼
                          CAN Driver（can0/can1…）
```

| 模块 | 唯一拥有 | 输入 | 输出/动作 | 不负责 |
|---|---|---|---|---|
| ComM（轻量） | 每通道用户请求位图、请求合成结果 | APP/UDS/PowerMgr 的 `want`；CanSM 通道状态、CanNm 网络状态 | 向 CanSM 发通道请求、向 CanNm 发网络请求；向用户报告 requested / actual | 不碰硬件、不发帧、不做 NM 协议、不决定 ECU 低功耗 |
| CanSM | 每通道状态、重试/恢复计时、收发器与控制器启停序列 | ComM 通道请求；CanIf 的 `bus_off` / `status_error` | `cantrcv_cfg` / `cantrcv_set`、`can_bus_t.init` / `status`、CanIf 通道门控 | 不发 NM 帧、不解析路由、不拥有 CanIf 的 `bus_off` |
| CanNm | 网络状态与计时器、NM 帧内容 | ComM 网络请求；CanIf 路由回来的 NM 帧 | 通过 `canif_send_latest` 发 NM 帧（仅通道 ONLINE 时）；向 ComM 报网络状态 | 不碰控制器/收发器、不解码 DBC 信号、不做 UDS |

边界沿用现有实现：CanIf 拥有队列、路由、`bus_off` / `status_error`（`src/mid/canif/canif.h:31-49`）；收发器拥有模式状态（`src/include/ulp/can_trcv.h:35-43,85,121`）；CAN 驱动拥有寄存器与邮箱；DBC / UDS 拥有协议语义。三者只经由这些接口协作。

## 2. 一次完整走查

场景：EVB 产品，CAN0 = 物理通道 0，1 ms 前台循环；现有参数 `0x7E0/0x7E8`、`0x3E` 请求字节 `02 3E 00`、响应 `02 7E 00`，CanIf 队列 RX 32 / TX 16，周期报文 `0x180` 20 ms。NM 参数为**示例**（待网络矩阵给定）：NM ID `0x4A0`、周期 500 ms、NM-Timeout 2000 ms、Prepare Bus-Sleep 200 ms、Node ID `0x21`；一网络对一通道。

1. **0 ms，上电**：板级声明 `cantrcv_tja1042_t can_trcv[4]` 与引脚；`cantrcv_tja1042_init(&can_trcv[0], GPIO_HANDLE(CAN0_STB))` 完成绑定，`can_trcv[0].base.state = UNINIT`。这里只有结构体绑定。
2. **0 ms，通信初始化**：产品 `comm_init` 顺序为 DBC 绑定 → UDS 实例 → `canif_init`（只绑定端口/路由与队列，不碰硬件，也不再在末尾调用 `canif_status_run`）→ `can_sm_init` / `can_nm_init` / `com_m_init`。所有用户位图初值为 0，各通道 `online=false`。产品随后调 `com_m_request(COM_M_USER_APP, 0, true)`。
3. **1 ms，第 1 轮主循环**：`comm_rx_run(1, 1)` 先 `canif_status_run()`（CAN0 尚未 online，跳过驱动状态读取，见 §4.5②）；`com_m_run(1)` 把 APP 请求转给 CanSM 与 CanNm；`can_sm_run(1)` 进入 OFFLINE 执行六步启动序列：`cantrcv_cfg` → STB=HIGH（STANDBY）→ 配置 CAN0 RX/TX 引脚 → `can0.init(&cfg)`（500 kbit/s）→ `can0.status(&st)` 成功 → `cantrcv_set(NORMAL)`（STB=LOW）→ `canif_set_online(0, true)` → `canif_attach(0)`（读一次 `status` 建 `bus_off_generation` 基线并安装 RX 回调）。六步全成功才写 ONLINE，`com_m_channel_online(0)` 为 true；任一失败按 §3.1 回滚。CanNm 在下一轮 `com_m_run` 才看到通道 ONLINE（`can_nm_set_online`）。
4. **3 ms，第 3 轮**：`comm_tx_run` 到达 `0x180` 的 20 ms 周期点，生成绑定经 `canif_send_latest` 入队；`canif_tx_run` 交给驱动。CanSM 处于 ONLINE，只旁观这个逐帧路径。
5. **40 ms**：Kvaser 在 CAN0 发 `0x7E0` 3 字节 `02 3E 00`。CanIf 首条精确路由命中 `comm_diag_receive`；诊断层为本次诊断请求调 `com_m_request(COM_M_USER_DIAG, 0, true)`，位图 = APP|DIAG。响应 `02 7E 00` 经 `canif_send` 入队。
6. **5040 ms**：TesterPresent 的 S3 超时点后，诊断层释放 `com_m_request(COM_M_USER_DIAG, 0, false)`；位图仍有 APP，ComM 保持 FULL，CanSm 保持 ONLINE，CanNm 保持网络。
7. **8000 ms**：产品释放 APP（例如下电准备），位图 = 0。ComM 调 `can_nm_request(0, false)`；CanNm 进入 READY_SLEEP，停止主动发 NM 帧，等待他节点或超时。
8. **10000 ms**：最后一帧 NM 之后 2000 ms 内没有新 NM 帧，CanNm 进入 PREPARE_BUS_SLEEP；再 200 ms 后进入 BUS_SLEEP，并通过 ComM 回调报告“网络可睡”。
9. **10200 ms**：ComM 将通道模式降为 NO_COMMUNICATION，向 CanSM 请求关闭通道；CanSM 执行停止序列（CanIf 通道 `canif_set_online(0, false)` → `cantrcv_set(STANDBY)`），进入 NO_COM。总线静默；MCU 仍在运行，网络睡眠不同于 ECU 低功耗。
10. **11000 ms**：APP 重新请求 → ComM 向 CanSM 请求通道、向 CanNm 发 `can_nm_request(0, true)` → CanSM 重走启动序列回 ONLINE → CanNm 进入 REPEAT_MESSAGE（500 ms）→ NORMAL_OPERATION；周期帧 `0x180` 的相位重新开始。

```text
ms      0     1       40       5040      8000      10000     10200    11000
        初始化  启动序列  UDS 3E    诊断释放   APP 释放   NM 超时   Prepare 完  重新请求
状态            ONLINE            ONLINE(APP)      READY_SLEEP → BUS_SLEEP   ONLINE
```

## 3. 状态机

### 3.1 CanSM（每通道）

```text
                  want=true
     ┌──────────┐ ─────────► ┌──────────┐  启动序列全部确认   ┌──────────┐
     │  NO_COM  │            │ OFFLINE  │ ──────────────────►│  ONLINE  │
     │ 待机不驱动 │ ◄───────── │ 准备/停用/ │                    │ 正常收发 │
     └──────────┘ 停用完成或  │ 重配中    │◄─────────────────── │          │
          ▲      ① 失败      └────┬─────┘  want=false / 可睡   └────┬─────┘
          │                        │                                │
          └────────────────────────┘                     bus_off 或 status_error
                                      ┌────────────────────────────┘
                                      ▼
                                ┌──────────┐   驱动 status 回到 ERROR_ACTIVE
                                │ BUS_OFF  │────────────────────────► ONLINE
                                │ 停止提交  │
                                └────┬─────┘
                                     │ ② 恢复等待超阈值
                                     └──────────► OFFLINE（重配路径）
```
（图中省略 BUS_OFF + `want=false` → NO_COM 的停用路径，见下表末行。）

| 迁移 | 动作 | 确认条件 |
|---|---|---|
| NO_COM → OFFLINE | 读取请求，准备启动序列 | 进入即计时 |
| OFFLINE → ONLINE（启动） | ① `cantrcv_cfg`（STANDBY）② RX/TX 引脚 ③ `bus.init(cfg)` ④ `bus.status()` 成功 ⑤ `cantrcv_set(NORMAL)` ⑥ `canif_set_online(true)` → `canif_attach(ch)`（读 `status` 建 `bus_off_generation` 基线并装回调） | 六步都成功才写 `ONLINE`；顺序与 12-24 已验证基线一致：收发器 NORMAL 先于回调安装，先把 `online` 置 true 再开 NVIC，`attach` 成功后不会有帧落在 `online=false` 窗口 |
| OFFLINE → NO_COM | 启动失败（§5①），或 `want=false` 且停用已完成 | 失败回滚见 §5①；同一 `want` 边沿不自动重试，等新的请求边沿或产品重试 |
| ONLINE → OFFLINE（停用） | ① `canif_set_online(false)`（清 TX/RX 门控关闭）② `cantrcv_set(STANDBY)` | 两步成功；控制器保持已配置，RX 回调保留但在 `online=false` 时直接丢弃不入队 |
| ONLINE → BUS_OFF | 状态记 BUS_OFF，记进入时刻作恢复窗口起点；CanIf 已禁止 TX 拒纳入队并清掉未发队列 | 从 CanIf `bus_off` / `status_error` 读取 |
| BUS_OFF → ONLINE | 等驱动 `status()` 回到 ERROR_ACTIVE / ERROR_PASSIVE；CanIf 下一轮 `canif_status_run` 自动清 `bus_off` | 恢复路径①完成 |
| BUS_OFF → OFFLINE | 恢复超时走重配（②）；依赖回调重装接口（§4.5①） | 重配重跑一次六步启动序列 |
| BUS_OFF → NO_COM | `want=false`：`canif_set_online(false)` → `cantrcv_set(STANDBY)`（失败则 `cantrcv_cfg`） | 停用完成，恢复计时作废；不等 NM |

**启动失败回滚（§5①）**：从失败所在步倒序撤销。已置 `online=true` 则先 `canif_set_online(false)`；`bus.init(cfg)` 已执行则 `bus.init(NULL)`（屏蔽中断、清回调，与现有 `start_can_port` 失败分支一致）；收发器按当前 `state` 处理：`UNINIT`/`UNKNOWN` 用 `cantrcv_cfg()` 回 STANDBY（`UNKNOWN` 下 `cantrcv_set(STANDBY)` 非法），`STANDBY` 已完成，`NORMAL` 用 `cantrcv_set(STANDBY)`；收发器恢复失败记 `CAN_SM_ERR_TRCV` 并保持 `NO_COM`。失败后不得出现 `online=true` 或回调已装而收发器未确认的状态。

### 3.2 CanNm（每网络，字段表按 channel 索引；本版 1 网络 : 1 通道）

```text
                 本地请求 / 通道 ONLINE               周期到期
       ┌──────────┐ ──────────────────────► ┌──────────────────┐
       │BUS_SLEEP │                          │ REPEAT_MESSAGE   │
       └──────────┘                          └────────┬─────────┘
            ▲                                         │ repeat_ms 到期
            │ prepare_ms 到期                          ▼
       ┌────┴───────────────┐                  ┌──────────────────┐
       │PREPARE_BUS_SLEEP   │                  │ NORMAL_OPERATION │
       │仍可收 NM 帧          │                  │ 周期发 NM 帧      │
       └────▲───────────────┘                  └────────┬─────────┘
            │ NM-Timeout 到期、无新 NM 帧               │ 本地释放
            │                                 ┌─────────▼─────────┐
            └─────────────────────────────────│ READY_SLEEP       │
                                              │ 停止主动发送       │
                                              └───────────────────┘

PREPARE_BUS_SLEEP 收到 NM 帧 → NORMAL_OPERATION（恢复网络保持）
```

| 触发 | 结果 | 说明 |
|---|---|---|
| 本地 `can_nm_request(channel, true)` | 进入 REPEAT_MESSAGE，周期发 NM 帧 | 网络保持的起点 |
| 收到任意节点 NM 帧 | 刷新 NM-Timeout；进入/保持 NORMAL 或 REPEAT | 过滤自身回环的 NM ID |
| 本地释放 | NORMAL → READY_SLEEP | 停止主动发送，等待他节点 |
| READY_SLEEP 下 NM-Timeout 到期 | 进入 PREPARE_BUS_SLEEP，计 prepare_ms | 报告 ComM 准备睡 |
| PREPARE_BUS_SLEEP 下收到 NM 帧 | 回 NORMAL_OPERATION，并立即补发一帧 NM | 本版取舍：不经过 Repeat Message（与 AUTOSAR 不同），补发一帧避免对端先睡；若产品要求严格对齐 AUTOSAR 再改 |
| Prepare 到期 | 进入 BUS_SLEEP，报告 ComM “可降 NO_COM” | 物理上收发器随后由 CanSM 切 STANDBY |
| BUS_SLEEP + 本地请求 | 进入 REPEAT_MESSAGE | 通道先由 CanSM 恢复 ONLINE；总线唤醒源不在 CanNm 内 |
| 通道非 ONLINE（`can_nm_set_online(ch,false)`） | 冻结：状态保持，不发 NM 帧、不推进周期/Prepare 计时、不记 `tx_drop`；恢复 ONLINE 后继续 | 由 ComM 每轮按 `com_m_channel_online()` 同步；避免启动失败或 BUS_OFF 期间空转累计丢弃 |

**时间基准**：`can_nm_run(now_ms, elapsed_ms)` 与 `comm_rx_run(now_ms, elapsed_ms)` 同一时钟域。周期/Repeat/Prepare 用 `elapsed_ms` 增量推进；NM-Timeout 用 `now_ms - last_nm_rx_ms`（无符号回绕）判定，`last_nm_rx_ms` 取 `can_nm_receive` 的 `received_ms`（真实到达时刻，不受队列延迟影响）。超时判定与计时推进都只在 `elapsed_ms>0` 的本轮执行，保持 §5-⑩ 的"漏调不补偿"口径。`can_nm_receive` 在通道非 ONLINE 时不应被路由到达（CanIf RX 门控），若被调用则忽略。

NM 帧的字节布局（Node ID / Control / 用户数据）、ID、周期与各超时值属于产品网络矩阵输入，本篇不虚构；上表只定义状态行为。

### 3.3 ComM（轻量）

```text
       位图 != 0（任一用户请求）
   ┌───────────────────────────────────────────►┌───────────────────────┐
┌──┴──────────────────┐                         │ FULL_COMMUNICATION    │
│ NO_COMMUNICATION    │◄────────────────────────│ requested = FULL      │
│ requested = NONE    │ 位图==0 且 CanNm 报      │ actual = CanSM.online │
└─────────────────────┘ BUS_SLEEP               └───────────────────────┘
```

- 状态分别保存、分别输出：`com_m_requested_mode(channel)`（用户位图合并）、`com_m_channel_online(channel)`（CanSM 通道 ONLINE）、`can_nm_network_sleeping(channel)`（网络是否可睡）；不把“已请求”和“已通信”合成一个布尔量。
- 进入 FULL：任一用户请求 → 向 CanSM 发通道请求（`want=true`）+ 向 CanNm 发网络请求（`want=true`，仅配置了 CanNm 的通道）。
- 进入 NO：用户位图 = 0 时，**只有**"配置了 CanNm **且**通道当前 ONLINE"才等 `can_nm_network_sleeping(channel)`（BUS_SLEEP）后再向 CanSM 发 `want=false`；其余情况（未配 CanNm、通道 OFFLINE/BUS_OFF/NO_COM、或启动失败）由 ComM 直接向 CanSM 发 `want=false`，不等 NM 超时。理由：通道本来就没在通信，等 NM 只会拖住休眠；BUS_OFF 期间本地已发不出 NM 帧。
- 每轮 `com_m_run` 末尾按 `com_m_channel_online(channel)` 调 `can_nm_set_online(channel, online)`，把通道可用性喂给 CanNm；CanNm 不反向调用 ComM/CanSM。
- **未配置 CanNm 的通道**（如分期 A 的直通模式或不管理网络的通道）：用户位图 = 0 时 ComM 直接向 CanSM 发 `want=false`，不等网络状态；只有配置了 CanNm 的通道才走上述网络可睡路径。
- **SILENT 模式不在本版**：当前没有“只听不发”的产品需求；后续出现时按同一位置加状态。

## 4. 接口与数据

### 4.1 文件与归属

| 文件 | 内容 | 所有者 |
|---|---|---|
| `src/mid/com_m/com_m.c/.h` | 用户请求位图、请求合成、运行入口 | 中间层 |
| `src/mid/can_sm/can_sm.c/.h` | 通道状态机、启动/停止/恢复序列 | 中间层 |
| `src/mid/can_nm/can_nm.c/.h` | 网络状态、NM 帧、超时 | 中间层 |
| `src/boards/cvm0146_evb/board_cfg.c` | 保留 `cantrcv_tja1042_t` 实例、引脚句柄与 `cantrcv_tja1042_init` 绑定；启停序列迁出 | 板级 |
| `src/tasks/cvm0146_evb/canif_cfg.c` | `comm_routes[]` 在 DBC 通配前加 NM 路由；`can_sm_port_t` 表与 `can_nm_cfg_t` | 产品配置 |

### 4.2 接口草案（待实现）

```c
/* com_m.h —— 轻量用户请求仲裁；产品、UDS、PowerMgr 只调这里 */
typedef enum { COM_M_USER_APP = 0, COM_M_USER_DIAG, COM_M_USER_POWER, COM_M_USER_NUM } com_m_user_t;
typedef enum { COM_M_NO_COMMUNICATION = 0, COM_M_FULL_COMMUNICATION } com_m_mode_t;

int com_m_init(void);                                             /* 清空用户位图与状态 */
int com_m_request(com_m_user_t user, unsigned channel, bool want);/* 幂等；返回是否接受 */
com_m_mode_t com_m_requested_mode(unsigned channel);             /* 仅用户请求合并结果 */
bool com_m_channel_online(unsigned channel);                      /* CanSM ONLINE 且无 status_error */
void com_m_run(uint32_t elapsed_ms);                              /* 推进向 CanSM/CanNm 的请求与反馈 */
```

```c
/* can_sm.h —— 每通道的控制器与收发器启停；CanTrcv 唯一调用者 */
typedef enum { CAN_SM_NO_COM = 0, CAN_SM_OFFLINE, CAN_SM_ONLINE, CAN_SM_BUS_OFF } can_sm_state_t;
typedef enum {
    CAN_SM_OK = 0, CAN_SM_ERR_TRCV, CAN_SM_ERR_PIN, CAN_SM_ERR_INIT,
    CAN_SM_ERR_STATUS, CAN_SM_ERR_ONLINE, CAN_SM_ERR_BUS_OFF
} can_sm_result_t;  /* 对应现有 evb_can_start_t 的粒度，不丢逐口原因 */

typedef struct {
    unsigned channel;        /* 物理通道号；查表按此字段，不用数组下标 */
    const can_bus_t *bus; cantrcv_t *trcv; uint32_t baud_rate;
    int rx_pin; int tx_pin;  /* 板级提供的引脚句柄（迁移自 start_can_port） */
    bool required;           /* 产品必需口；启动失败影响产品 communicationReady */
} can_sm_port_t;

int  can_sm_init(const can_sm_port_t *ports, unsigned count);     /* 只绑定，不碰硬件 */
int  can_sm_request(unsigned channel, bool want);               /* ComM 调用；幂等保存目标 want，返回 0 接受 / -1 非法通道 */
void can_sm_run(uint32_t elapsed_ms);                           /* 读 CanIf 状态、启停/恢复；只在 want 边沿或恢复条件满足时动作 */
can_sm_state_t can_sm_state(unsigned channel);
bool can_sm_required_ready(void);                              /* 所有 required 口均 ONLINE；产品 communicationReady 输入 */
unsigned can_sm_failure_count(unsigned channel);
can_sm_result_t can_sm_last_result(unsigned channel);          /* 最近一次启动/恢复失败原因 */
```

**请求与重试语义**：`can_sm_request` 只保存目标 `want` 并返回是否接受，不直接驱动硬件；相同 `want` 重复调用是空操作，不触发重试。启动失败后保持 `NO_COM`，直到 `want` 出现 false→true 边沿（产品/ComM 先释放再请求）才会重跑启动序列。`can_sm_state` 返回 `NO_COM` 期间 `online` 必为 false。

```c
/* can_nm.h —— 网络保持/释放与 NM 帧；每个网络按 channel 索引 */
typedef struct {
    unsigned channel; uint32_t nm_id; uint8_t node_id;
    uint32_t cycle_ms; uint32_t timeout_ms; uint32_t repeat_ms; uint32_t prepare_ms;
} can_nm_cfg_t;

int  can_nm_init(const can_nm_cfg_t *cfgs, unsigned count);
int  can_nm_request(unsigned channel, bool want);               /* ComM 调用；幂等保存目标 want */
void can_nm_run(uint32_t now_ms, uint32_t elapsed_ms);          /* 遍历各网络：周期发帧、计时；仅 ONLINE 通道工作 */
void can_nm_set_online(unsigned channel, bool online);          /* ComM 每轮同步通道可用性；false 冻结发送与计时 */
void can_nm_receive(unsigned channel, const can_msg_t *msg, uint32_t received_ms); /* CanIf 路由回调 */
bool can_nm_network_sleeping(unsigned channel);                 /* ComM 读取：该网络是否可睡（BUS_SLEEP） */
```

`can_nm_receive` 的签名与 `canif_route_t.receive` 一致（`src/mid/canif/canif.h:27`）。`can_nm_run` 与 `comm_rx_run` 同用 `(now_ms, elapsed_ms)`：周期/Prepare 用增量，NM-Timeout 用 `now_ms - last_nm_rx_ms` 绝对值（见 §3.2 时间基准）。`can_nm_set_online` 让 CanNm 不反向依赖 ComM/CanSM 头文件。`can_nm_cfg_t.channel` 与 `can_sm_port_t.channel` 都是物理通道号，各自按字段查表；两个表的 channel 集合必须一致。

**命名避开产品已有符号**：产品 `comm.c` 已有 `comm_init` / `comm_rx_run` / `comm_diag_receive`（`src/tasks/cvm0146_evb/comm.c:157,195,118`），所以 ComM 用 `com_m_*` 前缀，沿用 `can_trcv` / `can_sm` / `can_nm` 的模块缩写风格。

### 4.3 数据所有权

| 数据 | 写入者 | 读者 | 单位/寿命 | 备注 |
|---|---|---|---|---|
| 用户请求位图 `user_mask[channel]` | ComM | ComM、产品查询 | 位掩码，持久到下次请求变化 | 每用户每通道一 bit |
| CanSM 通道状态、失败计数、恢复计时 | CanSM | ComM、产品 | 枚举/毫秒 | 只有迁移成功才写新状态 |
| CanNm 状态、NM 年龄、周期计时 | CanNm | ComM、产品 | 枚举/毫秒 | 周期/Prepare 由 `elapsed_ms` 推进；NM-Timeout 由 `now_ms - last_nm_rx_ms` |
| CanIf `bus_off` / `status_error` / `bus_off_generation` | CanIf（`canif_status_run`） | CanSM、产品诊断 | 由驱动 `status()` 刷新 | 只有 `online=true` 的通道才读硬件；`online=false` 时不轮询，两标志保持 false，避免未配置控制器被误报 `status_error` |
| CanIf 通道在线门控 `online`（提案） | CanSM 调 `canif_set_online` 写入；`canif_init` 复位为 false | CanIf 的 `receive` / `queue_tx` / `sync_tx_status` / `canif_tx_run` | bool | false：入队返 `CANIF_TX_OFFLINE`（不计 `tx_drop`）、清 `tx_buf`；ISR 回调直接丢弃不入队、不计 `rx_drop`；`sync_tx_status` 不读硬件；`canif_tx_run` 跳过该路；不写 `bus_off` |
| `cantrcv_t.state` | CanTrcv 基类（`cantrcv_*`） | 板级诊断 | 枚举 | 只有 `cantrcv_cfg/set` 写（`can_trcv.h:95,151`） |
| CanIf 队列与统计 | CanIf / 业务 | CanIf、Shell | 现有 | 统计口径变化仅一处：`online=false` 拒收不计 `tx_drop`（否则正常休眠期间 DBC 周期帧会让 `tx_drop` 持续增长） |

### 4.4 调用顺序与数据流

```text
上电（产品 comm_init）:
  board_cfg: 声明 can_trcv[4] + cantrcv_tja1042_init()（只绑定）
  comm_init 顺序:
    Dbc 绑定 → UDS 实例
    → canif_init（只绑定端口/路由与队列，不安装硬件回调）
    → can_sm_init(ports) / can_nm_init / com_m_init
    → 业务 com_m_request(COM_M_USER_APP, ch, true)
    → 首次 can_sm_run()（在第 1 轮主循环）完成通道启动序列（六步，见 §3.1）:
        cantrcv_cfg(STANDBY) → 引脚 → bus.init → bus.status 成功 → cantrcv_set(NORMAL)
        → canif_set_online(ch, true) → canif_attach(ch)（读 status 建基线 + 装 RX 回调）
    （cvm0146_evb.c:121 的 evb_can_init 不再由板级执行启停；comm_init 只做协议/路由/队列绑定）
    产品 communicationReady 改由 comm_init()==0 且 can_sm_required_ready() 判定

每 1 ms（前台）:
  comm_rx_run(now, elapsed):
     canif_status_run()   → 先刷新 CanIf 状态（仅 ONLINE 通道读硬件）
     com_m_run(elapsed)   → 合并用户位图，发 CanSM/CanNm 请求；同步 can_nm_set_online()
     can_sm_run(elapsed)  → 通道启停/恢复，读 CanIf 状态
     can_nm_run(now, elapsed) → NM 计时/发帧/收帧后的状态推进（仅 ONLINE 通道）
     Uds_Run(&uds)        → 既有诊断
     canif_rx_run()       → 路由（仅 ONLINE 通道分发的帧；含 NM 与 DBC 路由）
  comm_tx_run(elapsed): dbc_bind_tx_elapsed → canif_tx_run

时间源: 模块计时以调用者传入的 elapsed_ms 推进（0 = 本轮不推进）；NM-Timeout
       用 now_ms 与帧的 received_ms 比较，两者同一时基；沿用 comm_rx_run 的
       elapsed>0 语义与 DBC/CanBuf 的单调整数模型。
```

**一轮内的可见性**：某个用户在本轮 `canif_rx_run` 里调 `com_m_request`（如诊断收到 `0x7E0`），其请求在下一轮 `com_m_run` 生效；CanSM/CanNm 的状态变化在下一轮被 ComM 读取。1 ms 周期的延迟是默认语义。

### 4.5 必须新增或调整的接缝（现状已核对）

**① CanIf 的回调安装与绑定分离**。现状 `can_init()` 会清空 `dev.on_rx/on_err`、`rx_count=0`（`src/drivers/can/can0_cvm0146.c:158-175`）；`canif_init()` 只允许首次绑定（`if (ports || ...) return -1;`，`src/mid/canif/canif.c:128-132`），并在同一次调用里对每个端口 `ioctl(CAN_IOCTL_ISR_RX0, receive)` 安装回调（`:184-198`）。因此设想的拆分是：`canif_init` 只建立端口/路由表与队列（不装回调，**删除末尾的 `canif_status_run()` 调用**，因为此时控制器尚未配置），把"逐通道安装回调 + 建立 `bus_off_generation` 基线"移入 `canif_attach(channel)`：先读一次 `bus->status()`，成功才 `ioctl(CAN_IOCTL_ISR_RX0, receive)` 并写入基线、清 `bus_off/status_error`，读失败或 ioctl 失败返回负值（不装回调）。CanSM 在 `bus.init(cfg)`→`status` 成功后、`cantrcv_set(NORMAL)` 之后调用。重配路径再次 `canif_attach` 即可恢复；没有这层拆分的话，CanSM 重跑 `bus.init()` 后 RX 中断收不到、邮箱无人取（§5-⑤）。

**② CanIf 的每通道在线门控（必须同时管 RX 与状态轮询）**。现在只有 `bus_off` / `status_error` 阻止 `canif_send`（`canif.c:214-217,347-355`），`receive` 与 `dispatch` 没有任何离线判断：即便收发器在 STANDBY 或启动失败，只要控制器还在，帧仍会进 `rx_buf` 并路由给 DBC/UDS。仅挡住 TX 不够。因此 `online` 的语义定为：

- `online=false`（`canif_init` 复位为 false）：`queue_tx` **先判 `!online`**，命中即返回 `CANIF_TX_OFFLINE` 且**不累加 `tx_drop`**（之后才走现有 `bus_off` / `status_error` 分支，那些仍计 `tx_drop`）——休眠期间 DBC 周期发送每次都会撞在这里，见 §5-⑬；`canif_set_online(ch,false)` 立即 `can_tx_clear`，**被清掉的已入队帧仍计入 `tx_drop`**（已受理后丢弃，如实计数）；`canif_tx_run` 对该路直接跳过。
- `receive`（ISR 回调）在 `!port->online` 时直接返回：不入 `rx_buf`、不计 `rx_drop`；`canif_set_online(false)` 同时清空 `rx_buf`（旧帧不交付，不计 `rx_drop`）。回调可保留不卸载（省一个 `canif_detach` 接口），RX 门控由标志完成。
- `sync_tx_status` 在 `!port->online` 时不读 `bus->status()`，直接保持 `bus_off=status_error=false`、`discard` 清 TX。原因：迁移后首轮 `canif_status_run` 在首次启动序列之前运行，此刻控制器未配置，`status()` 会失败并置 `status_error=true`，而 `comm_observe_status`（`cvm0146_evb.c:178`）会把它采成故障；且 `online=false` 期间本就不该轮询硬件。
- `online=true` 只由 CanSM 在启动序列成功收尾时置位（此时 `canif_attach` 已建好基线），`bus_off` 仍由 CanIf 独占写。

```c
/* 拟新增的 CanIf 接缝（接口变更，需单独评审） */
int  canif_attach(unsigned channel);                  /* 读 status 建基线 + 安装 RX 回调；失败返回 -1 不装回调 */
void canif_set_online(unsigned channel, bool online); /* true: 允许收发；false: 拒入队(不计 tx_drop)/清 tx/rx 缓冲/跳过状态轮询/ISR 丢弃 */
```

**③ 启动序列搬迁**。现有 `start_can_port`（`src/boards/cvm0146_evb/board_cfg.c:134-164`）包含 `cantrcv_cfg`→引脚→`bus.init`→`status`→`cantrcv_set(NORMAL)`；`evb_can_init(required_ports)` 由 `cvm0146_evb.c:121` 在 `comm_init()` 之前调用，且 `cvm0146_evb.c:133` 用 `if (can_start_result == 0)` 把 `comm_init()` 整个挡住。规划后：板级只保留 `cantrcv_tja1042_init`（实例绑定）与引脚声明；`start_can_port` 迁入 `can_sm`（加 `canif_set_online`/`canif_attach` 收尾）；`evb_can_init` 不再启动硬件，产品必须**去掉该门闸**：无条件执行 `comm_init()`，`communicationReady = comm_init()==0 && can_sm_required_ready()`（在首轮 `can_sm_run` 后判定或由主循环查询）。失败采样改由 `comm_observe_status`（`status_error/bus_off`）+ `can_sm_last_result()`/`can_sm_failure_count()` 驱动 `evb_health.can_start`，`evb_health.comm_init` 仍表示协议/路由绑定结果；不要保留"启动失败就不 `comm_init`"的旧顺序。`can_sm_port_t`、CanIf 端口表与 `can_nm_cfg_t` 都以 `channel` 字段查找，三者 channel 集合一致；`can_cfg_t` 除波特率外的字段（`CAN_CFG_DEF` 的 loopback/silent）如需可配应在 `can_sm_port_t` 携带完整 `can_cfg_t`，本版沿用 `CAN_CFG_DEF` + 500 kbit/s。

**④ NM 路由与发送**。产品 `comm_routes[]` 当前有两条诊断精确路由和两条 DBC 通配（`mask = CAN_MSK_RTR`，`src/tasks/cvm0146_evb/canif_cfg.c:71-82`）。NM 路由插在诊断路由之后、DBC 通配之前，`mask = STD_DATA`（`canif_cfg.c:25`）、`receive = can_nm_receive`；否则 NM 帧会被 DBC 通配路由收走（DbcComm 无匹配条目，帧被丢弃）。发送用 `canif_send_latest(channel, &msg)`（与 DBC 周期帧同一路径）：NM 是周期帧，同 ID/IDE/RTR 只应有最新一帧待发，避免控制器 BUSY 时 16 个槽被旧 NM 帧堆满、恢复后突发；`canif_send_latest` 不会越过主动帧屏障。返回值只代表入队/忙/离线/非法（§5-⑦）；仅在通道 ONLINE 时调用。

**⑤ 已实现接口的跨平台限制**：`canif_status_run()` 仅在 `CONFIG_CPU_CVM0146 == 1` 有实现（`src/mid/canif/canif.c:363`）；新增 CPU 需先提供等价状态源。

**⑥ 产品诊断的离线判定**。`comm.c:70-74` 的 `diag_offline()` 只读 CanIf 的 `bus_off/status_error`；而离线时 `canif_status_run` 不再置 `status_error`（上述②），必须加上 `!port->online`（或直接用 `!com_m_channel_online(0)`），否则进入 NO_COM 后诊断仍可能尝试应答、`IsoTp_Abort` 也不会触发。`canif_set_online(false)` 清 TX 不回调 `tx_failed`（与现有 `bus_off` 清队列一致），所以诊断中止仍依赖 `diag_offline()` 的周期检查。DBC RX/TX 的使能时机维持现有 `comm_init` 与 `comm_set_dbc_rx` 机制，本设计不新增每帧钩子；休眠期间 DBC 周期发送会持续收到 `CANIF_TX_OFFLINE` 并按 `TX_OFFLINE_RETRY_MS` 重试，因不计 `tx_drop` 而无统计污染（如需彻底停止可在 B 阶段由 ComM 调现有 `dbc_bind_enable_tx(node,false)`，本版不改）。

## 5. 失败语义与反例（出口编号）

| # | 触发 | 软件动作/去向 | 对应物理后果 |
|---|---|---|---|
| ① | CanSM 启动某一步失败（`cantrcv_cfg` / 引脚 / `bus.init` / `status` / `cantrcv_set(NORMAL)` / `canif_set_online` / `canif_attach`） | 按 §3.1 回滚：`online=false`（若已置）、`bus.init(NULL)`（若已 init）、收发器按 `state` 用 `cantrcv_cfg`/`cantrcv_set(STANDBY)` 回待机；回 NO_COM，失败计数 +1，`last_result` 记录步骤；同一请求边沿不自动重试 | 总线没有本节点驱动；对外只能说“请求已登记” |
| ② | BUS_OFF 持续超过恢复窗口或 status 一直 error | 进入 OFFLINE 尝试重配；缺回调重装接口时停在 OFFLINE 上报失败；`want=false` 则直接停用回 NO_COM（§3.1） | 该口不参与收发；错误不再由本节点推高 |
| ③ | `canif_find` 读不到口 / `canif_status_run` 未运行 | CanSM 保持上次状态并记失败，不误报 ONLINE | 启动顺序或跨平台错误时，通信状态不可信 |
| ④ | 恢复后旧队列被重放 | CanIf 在 `bus_off` / `bus_off_generation` 变化时已清 TX（`canif.c:347-357`）；CanSM 不保留旧请求 | 恢复后不发拥塞期旧命令，只对未来新请求负责 |
| ⑤ | `bus.init()` 重配未重装 RX 回调 | RX 中断不回、邮箱满/覆盖（`rx_count` 清零）；必须前置 `canif_attach`（读 status 建基线成功才装回调） | 接口“看起来 ONLINE”却收不到帧 |
| ⑥ | NM 帧进入 DBC 通配路由 | `comm_dbc_receive` 匹配不到 ID，帧丢弃；CanNm 见不到他节点帧 | 本节点 NM-Timeout 按本地时钟推进，可能误睡/不睡 |
| ⑦ | NM 帧 `canif_send_latest` 返回 BUSY/OFFLINE | 仅 ONLINE 通道才调用；BUSY 记 `tx_drop`，本周期不重试，下一周期再发；OFFLINE 不应出现（出现说明通道刚掉线，停止本轮发送不计数） | 网络保持帧少一帧；持续则对端在 NM-Timeout 后睡 |
| ⑧ | 把 `TJA1042` 的 STANDBY 当 ECU 睡眠 | CanNm BUS_SLEEP 只到收发器待机，MCU 仍活动；无唤醒定时/引脚路径 | 低功耗预期落空；无总线唤醒证据（`can_trcv.h:40` 的 SLEEP 语义；TJA1042 无 SLEEP） |
| ⑨ | 把 `com_m_request` 接受 / NM 帧入队当作“已通信” | 三个状态分开报告；`canif_send` = 软件队列受理 | 对外宣称已通信、对端已收均无依据（沿用现有四条成功语义） |
| ⑩ | `elapsed_ms=0` 或漏调 `*_run` | 定时不推进（`comm_rx_run` 仅在 `elapsed_ms>0` 调状态/超时，`comm.c:202`）；`can_nm_run(now, elapsed)` 的计时与超时判定都在 `elapsed>0` 分支 | NM/恢复超时不触发；不补偿过去时间 |
| ⑪ | `can_sm_request(true)` 在已处于 BUS_OFF 时到来 | 保持 BUS_OFF，不向 off 控制器叠加入队；不写 CanIf `bus_off` | 不增加错误计数；不产生双写者 |
| ⑫ | 未初始化就调 `com_m_request` | 返回失败；位图保持 0 | 上电早期不会意外启动通道或发 NM 帧 |
| ⑬ | 休眠/NO_COM 期间 DBC 周期发送持续调 `canif_send_latest` | `online=false` 拒收返回 `CANIF_TX_OFFLINE` 且**不计 `tx_drop`**；DBC 按 `TX_OFFLINE_RETRY_MS` 重试（`src/mid/dbc/dbc_tx.c:129-134`） | `tx_drop` 不因正常休眠增长；旧行为若把离线拒收计入 `tx_drop` 会误报故障 |
| ⑭ | 迁移后首轮 `canif_status_run` 读到未配置控制器 | `online=false` 时不读 `bus->status()`，`status_error/bus_off` 保持 false；`comm_observe_status`（`cvm0146_evb.c:178`）不会误采故障；启动失败改由 `can_sm_last_result`/失败计数反映 | 否则每块板首次上电必报一次假 `status_error` |
| ⑮ | 离线/停用期间总线上仍有帧到达（收发器待机泄漏或控制器未停） | `receive` 在 `!online` 直接返回，不入队、不路由、不计 `rx_drop`；`canif_set_online(false)` 清 `rx_buf` | 已停机通道不会把帧送进 DBC/UDS/NM |

## 6. 证据边界

| 已实现（基础，不是本设计已验） | 设计目标（本篇未实现） | 未验证 / 待定 |
|---|---|---|
| CanIf 队列 / 路由 / `bus_off` / `status_error` / `bus_off_generation`（`canif.c:342-360,363-369`） | 三个模块全部文件与接口 | 本设计 0 行代码；无 Host / 目标构建 / 实板 |
| `can_trcv.h` 基类状态机、TJA1042/TJA1043 ops；TJA1042 无 SLEEP | CanSM 启停序列、Bus-Off 恢复、状态报告 | Bus-Off 由谁恢复：FlexCAN `BOFFREC` 默认值与本设计假设未核实；需实板注入验证 |
| `can_init` / `canif_init` 的当前语义（`can0_cvm0146.c:158-175`、`canif.c:128-132`） | `canif_attach`、`canif_set_online`（含 RX 门控、离线不轮询、拒收不计 `tx_drop`） | 接缝是接口变更，需单独评审/提交；未实现 |
| EVB 启动顺序 `start_can_port` / `evb_can_init`（`board_cfg.c:134-164`）；12-24 板测：周期帧、UDS 3E、双路负载、离线恢复（见 `07-评审与验证/验证记录/board-test-2026-12-24-can.md`）；ORed/Error 中断与 `dev.on_rx` 开关语义（`can0_cvm0146.c:636-645,680-709`） | 迁移 `board_cfg` 启动到 CanSM、产品 `comm_init` 顺序、去掉 `cvm0146_evb.c:133` 的启动门闸 | 那些板测证明现有 CanIf/CanTrcv/DBC/UDS 基线，**不证明**本设计的 CanSM/CanNm/ComM 行为；`attach` 重装回调后 MB 中挂起帧的补收行为未实板验证 |
| `canif_cfg.c` 诊断精确路由 + DBC 通配（`:71-82`）；DBC 离线重试（`dbc_tx.c:120-135`） | NM 路由插入、NM 配置、产品通道表 | NM 报文 ID / 周期 / Node ID / 超时 / 网络映射：待产品网络矩阵给值 |
| — | ComM 用户请求（APP/DIAG/POWER）与 UDS S3 释放 | `Uds` 未暴露 S3 超时事件出口；DIAG 用户释放落点待定（UDS 配合或产品侧计时） |
| — | CanNm / CanSM / ComM 的低功耗联动 | ECU 真实睡眠/总线唤醒/电流：无硬件策略与测量；`sys_halt` 仅 WFI（见 `docs/02-系统设计/UFM系统总体架构设计.md` §8）；BUS_SLEEP 后远端 NM 帧唤醒路径未分配（TJA1042 需 RX 引脚唤醒中断，本设计未包含） |

| Host | 目标构建 | 实板 |
|---|---|---|
| 未运行（本设计无代码） | 未运行（无源码/工程变更） | 未运行（本设计无镜像） |

## 7. 实施分期与待确认

| 阶段 | 范围 | 进入/退出依据 |
|---|---|---|
| A 接缝与顺序 | `canif_attach` / `canif_set_online`（含 RX 门控与离线不轮询）；三模块骨架；ComM 仅 APP 请求；CanSM 接管启动序列；产品去启动门闸；CanNm 直通不启；行为等价 | Host 全量 + 双目标 + 现有 EVB 板测用例保持；统计口径除 `online=false` 不计 `tx_drop` 外不变；首轮无假 `status_error` |
| B 通道恢复 | CanSM Bus-Off 等待/重配/失败上报；`want=false` 停用；周期恢复重试 | Host 反例（bus_off、status_error、启动失败、重配失败）+ 台架 Bus-Off / 收发器待机恢复；先核对 BOFFREC/BOFFDONE |
| C 网络管理 | CanNm 帧与状态机、NM 路由、ComM DIAG/POWER 用户、UDS 释放接缝 | 需要网络矩阵 + UDS S3 释放方案；Host 状态机 + 双节点台架 |
| D 低功耗 | CanNm Bus-Sleep → ComM NO → CanSM NO_COM → 产品电源策略；总线唤醒路径 | 需要 PowerMgr/产品电源规范、TJA1042 唤醒路径与整机电流实测；未具备前不宣称 |

**待产品给输入**：
1. 网络与通道映射（EVB CAN0/CAN1 是否各自一个网络，TurnLamp 是否纳入）、NM 报文 ID / 周期 / NM-Timeout / Node ID，以及 NM PDU 字节布局与控制位定义。
2. ComM 用户集合与 UDS S3 释放落点（是否允许改 UDS 提供会话超时回调）。
3. CanIf 两处接缝（`canif_attach`、`canif_set_online`）是否接受为独立变更；其中 `online=false` 拒收不计 `tx_drop` 属于统计口径微调，是否接受。
4. PowerMgr 是产品策略还是平台模块；低功耗是否在近期路线内；BUS_SLEEP 后远端总线唤醒由谁负责（引脚唤醒中断/PowerMgr）。
5. `board_cfg.c` / `evb_can_init` 迁移是否连带 TurnLamp；`required_ports` 语义保留方式。
6. 休眠期间 DBC 周期发送是保留"持续拿 `CANIF_TX_OFFLINE` 重试但不计数"，还是由 ComM 调 `dbc_bind_enable_tx(node,false)` 停发。

## 附录 A　术语
- **通道**：一个 CanIf 物理通道（一个控制器 + 一个收发器）。
- **网络**：一组通过 NM 协调保持/休眠的节点；本版一网络对一通道。
- **请求（requested）**：ComM 收到的用户位图合并结果；与通道是否 ONLINE 分开。
- **ONLINE**：CanSM 启动序列已确认、CanIf 通道允许收发；不代表总线对端已收到。
- **Bus-Off generation**：CanIf 记录的驱动 Bus-Off 批次（`canif.h:43`），用于识别恢复代际并清旧 TX。
- **NM-Timeout / Prepare Bus-Sleep**：最后一个 NM 帧之后的保持窗口与准备工作窗口，参数由配置给出。

## 附录 B　外部对照
模块命名与三层职责沿用车规常用的 `CanSM / CanNm / ComM` 划分（AUTOSAR CP 中 CanSM 管通道控制器/收发器状态，CanNm 管网络状态，ComM 管用户请求仲裁）。本设计只取边界划分，不引入 PduR/ComM 全 API、部分网络、SILENT 模式或 DEM/DET 体系。

## 附录 C　源码与证据索引
| 问题 | 复核入口 |
|---|---|
| CanIf 回调安装、一次初始化 | [canif.c](../../../src/mid/canif/canif.c) 128–132、184–198 |
| `bus_off` / `status_error` 来源与清 TX | [canif.c](../../../src/mid/canif/canif.c) 342–360、363–369；[canif.h](../../../src/mid/canif/canif.h) 31–49 |
| TX 入队/离线拒收/`tx_drop` | [canif.c](../../../src/mid/canif/canif.c) 208–248（`queue_tx` 214–217 为离线分支） |
| `can_init` 清回调、ISR 开关 | [can0_cvm0146.c](../../../src/drivers/can/can0_cvm0146.c) 158–175、636–645、680–709 |
| 启停顺序（现状） | [board_cfg.c](../../../src/boards/cvm0146_evb/board_cfg.c) 134–164；[cvm0146_evb.c](../../../src/tasks/cvm0146_evb/cvm0146_evb.c) 121–140（`if (can_start_result == 0)` 门闸） |
| 主循环与产品通信 | [comm.c](../../../src/tasks/cvm0146_evb/comm.c) 157–228；[canif_cfg.c](../../../src/tasks/cvm0146_evb/canif_cfg.c) 25、54–64、71–82 |
| 诊断离线判定与 `IsoTp_Abort` | [comm.c](../../../src/tasks/cvm0146_evb/comm.c) 70–74、195–218 |
| 故障采样时机 | [cvm0146_evb.c](../../../src/tasks/cvm0146_evb/cvm0146_evb.c) 175–180；[canif_cfg.c](../../../src/tasks/cvm0146_evb/canif_cfg.c) 54–64 |
| DBC 周期发送与离线重试 | [dbc_tx.c](../../../src/mid/dbc/dbc_tx.c) 99–137；[comm.c](../../../src/tasks/cvm0146_evb/comm.c) 24–26 |
| CanTrcv 状态与 TJA1042 | [can_trcv.h](../../../src/include/ulp/can_trcv.h) 35–43、85–160；[can_trcv_tja1042.h](../../../src/include/ulp/can_trcv_tja1042.h) 37 |
| 已有实板基线 | [12-24 CAN 板测](../../07-评审与验证/验证记录/board-test-2026-12-24-can.md)；[CanIf 接收队列设计](CanIf接收队列设计.md) |
