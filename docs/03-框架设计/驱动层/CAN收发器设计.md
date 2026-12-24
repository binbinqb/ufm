# CAN 收发器驱动设计

**当前实现说明及待验边界。** §2 为 EVB 正常走查，§3～5 解释状态、接口及失败，§6 分级列证据，§7 单列后续改进。

**先分清三个结果。** 收发器驱动确认控制脚操作是否完成。板级代码决定本路能否进入通信初始化。报文是否出现在总线上由控制器状态和实际抓包判断。三者不能互相代替。

```text
产品启动   EVB 从 comm_ports 取得必需口，TurnLamp 要求 CAN0
    ↓
板级代码   让收发器待机 → 配置 RX/TX → 启动控制器 → 请求正常模式
    ├─ 控制路径  cantrcv_cfg / set → 型号实现 → STB 或 STB_N、EN
    └─ 数据路径  CanIf ↔ CAN 控制器 ↔ TXD/RXD ↔ 收发器 ↔ CANH/CANL
```

模式控制只在启动、指定的电源切换和故障恢复时执行。普通报文收发不经过模式接口，收发器不持有队列、信号或发送周期。

## 1. 定位、边界与对象

| 文件 | 责任 |
|---|---|
| `src/include/ulp/can_trcv.h` | 头文件即实现的基类：公共枚举、结果码、`cantrcv_ops_t`、`cantrcv_t` 和 `static inline` 公共方法。没有 `can_trcv.c`。 |
| `src/include/ulp/can_trcv_tja1042.h`、`src/drivers/can_trcv/can_trcv_tja1042.c` | TJA1042 子类：STB 一个脚，`NORMAL`/`STANDBY`。 |
| `src/include/ulp/can_trcv_tja1043.h`、`src/drivers/can_trcv/can_trcv_tja1043.c` | TJA1043 子类：EN、STB_N、可选 ERR_N，`NORMAL`/`STANDBY`/`SLEEP`。 |
| UJA1075 子类 | 尚未实现。后续加入用独立的 `can_trcv_uja1075.h/.c`，SPI 字段放在自己的结构体中，不改基类。 |

子类结构体把 `cantrcv_t base` 放在第一位，初始化时设置 `base.ops` 与 `base.state = CAN_TRCV_STATE_UNINIT`，板级通过 `&obj.base` 使用多态的公共方法。绑定时子类设初始 `state`；运行期状态由公共层统一修改。

基类不包含引脚、GPIO 或 SPI 字段；`cfg`/`set` 的具体访问方式全部由子类实现。板级拥有每个物理收发器的静态实例。现有 EVB 为四个物理编号各预留一个 `cantrcv_tja1042_t`。一次操作只允许一个串行上下文调用，不提供锁，不在 ISR 与任务间共享同一实例。

## 2. 一次完整走查：EVB CAN0 从待机到 500 kbit/s 通信

以正常上电的 EVB CAN0 为例，板级声明 STB 为 PC01、RX 为 PE04、TX 为 PE05；CAN0、CAN1 是本产品必需口。以下是代码顺序，管脚电平为请求值，不是再次采样的波形。

1. 板级绑定 TJA1042 实例，软件状态为 UNINIT。调用 `cantrcv_cfg` 设置 PC01 的 STB=1，成功后记录 STANDBY。此时并不参与正常帧收发。
2. 配置 PE04 RX、PE05 TX 复用，然后调用控制器 `init`，配置波特率 500000 bit/s。控制器的 `status` 返回 0 后才进入下一步。
3. 调用 `cantrcv_set(NORMAL)`，请求 STB=0；GPIO 操作成功后记录 NORMAL，该口启动结果为 `EVB_CAN_READY`。其它口分别执行同一板级流程。
4. 所有必需口 READY 后，产品调用通信初始化。CanIf 安装 RX 回调，前台开始处理收发。例如一帧 ID=0x180、DLC=8 由前台交给 CAN0 驱动，再由硬件经收发器上总线。普通帧不经过模式 API。

```text
PC01 STB=1 → 配置 PE04/PE05 → CAN0 init → status OK → PC01 STB=0
    STANDBY                  500 kbit/s              NORMAL → READY
```

软件 READY 只表示启动与模式请求按照上述条件返回成功，不证明实际电平、总线同步或对端收到帧。EVB 通过 comm_ports 生成必需口掩码；TurnLamp 明确使用 CAN0，掩码不限制已编入口的启动尝试。

## 3. 状态机

| 状态 | 含义 |
|---|---|
| `CAN_TRCV_STATE_UNINIT` | 子类 `init` 已绑定引脚/操作，但 `cantrcv_cfg` 尚未成功 |
| `CAN_TRCV_STATE_STANDBY` | 不参与正常数据帧收发，低功耗接收可报告唤醒，控制器可以初始化 |
| `CAN_TRCV_STATE_NORMAL` | 正常收发 |
| `CAN_TRCV_STATE_SLEEP` | 已完成休眠请求序列，实际睡眠和后续唤醒另行确认 |
| `CAN_TRCV_STATE_UNKNOWN` | 本次硬件访问失败，实际模式不可信 |

无需额外保存活动超状态。`state` 表示**驱动最后一次成功写出的模式**，不是引脚或寄存器回读；TJA1042/TJA1043 没有模式回读。`cantrcv_get` 只在三个活动且已知的状态返回 OK，`UNINIT`/`UNKNOWN` 返回失败。

`cantrcv_cfg()` 是重新建立控制接口并进入 `STANDBY` 的唯一入口，只允许从 `UNINIT`/`UNKNOWN` 调用。`cantrcv_set()` 的允许转换如下（行是当前状态，列是请求）：

| 当前 \ 请求 | `NORMAL` | `STANDBY` | `SLEEP` |
|---|---|---|---|
| `STANDBY` | 调用 ops，成功后 `NORMAL` | 同模式，OK，不写硬件 | 调用 ops；不支持则 `UNSUPPORTED`，成功后 `SLEEP` |
| `NORMAL` | 同模式，OK，不写硬件 | 调用 ops，成功后 `STANDBY` | `INVALID`（必须先回 `STANDBY`） |
| `SLEEP` | 调用 ops，成功后 `NORMAL`（唤醒） | `INVALID` | 同模式，OK，不写硬件 |
| `UNINIT`/`UNKNOWN` | `INVALID` | `INVALID` | `INVALID` |

规则依据与失败语义：

- `NORMAL ↔ STANDBY` 双向，`STANDBY → SLEEP`、`SLEEP → NORMAL`；`NORMAL → SLEEP` 必须经 `STANDBY`，`SLEEP → STANDBY` 不允许。
- 请求与当前模式相同直接返回 `CAN_TRCV_OK`，不调用 ops。
- 参数为空、模式非法或当前状态不允许该转换：`CAN_TRCV_INVALID`，不调用 ops。
- 子类返回 `CAN_TRCV_UNSUPPORTED`（例如 TJA1042 的 `SLEEP`）：状态保持原值，不改变硬件。
- 子类返回 `CAN_TRCV_IO` 或其它未预期失败：状态置为 `CAN_TRCV_STATE_UNKNOWN`。TJA1043 等多脚器件可能只写完一半引脚，不能继续相信旧模式；只有 `cantrcv_cfg()` 可以重新进入 `STANDBY`。
- `cfg` 失败时若子类返回 `UNSUPPORTED`（没有可用控制口）保持原状态；其它失败进入 `UNKNOWN`。

## 4. 接口、数据与硬件映射

| 接口 | 成功能说明什么 | 调用者还要处理什么 |
|---|---|---|
| 型号 init | 绑定引脚句柄和静态操作表，状态重置为 UNINIT | 没有操作硬件。缺少必需脚可能到 cfg 才被发现。运行中重新 init 会丢失旧记录 |
| cantrcv_cfg | 已按型号完成配置及待机输出序列 | 不代表控制器已初始化。不得在已知活动状态下当作重复配置使用 |
| cantrcv_set | 已完成请求序列，或命中同模式短路返回 | 同模式不会重写引脚。外部复位、掉电或其他模块改脚后缓存可能失效 |
| cantrcv_get | 返回最近一次已知的软件模式 | 失败时不更新输出，不能使用调用前残留的值。不能检测芯片自动唤醒 |
| cantrcv_tja1043_read_errn | 读取当前低有效标志 | 调用者先确认已配置、模式和采样时机。读取失败不能解释成没有故障 |

同一个物理实例只有一个控制者。板上 GPIO 表、调试命令、休眠逻辑不得绕过该对象直接改脚。若控制器或收发器独立掉电，先暂停相关通信并按产品规定重新建立硬件和软件状态。现有接口没有外部状态失效通知，不能靠再次请求同一模式完成恢复。


### 子类硬件映射

#### TJA1042

型号依据见附录 B。待机仍可能通过低功耗接收路径反映总线活动，不能据此认为正常报文接收已恢复。

STB HIGH 为 `STANDBY`，LOW 为 `NORMAL`。`cfg` 调用 `gpio_cfg_h` 后写 STB HIGH；没有 `SLEEP` 引脚/模式，因此 `STANDBY` 下请求 `SLEEP` 返回 `CAN_TRCV_UNSUPPORTED`，状态保持。没有错误输出，不提供 `get_err`。

#### TJA1043

型号依据见附录 B。下图按 **STB_N、EN** 排列，0 为低，1 为高。仅用于说明电源有效且没有覆盖条件时的请求顺序。实际模式还取决于起始状态、欠压及唤醒标志。

```text
待机 00 ── STB_N 拉高 ──→ 只听 10 ── EN 拉高 ──→ 正常 11
正常 11 ── EN 拉低 ─────→ 只听 10 ── STB_N 拉低 → 待机 00

待机 00 ── 保持 STB_N 低，再拉高 EN ──→ 请求入睡 01
                                      ├─ 条件满足 → Sleep，INH 高阻
                                      └─ 保持期内唤醒或改脚 → 不能认定已睡
```

1. 配置时，现有实现先配置 EN、STB_N 和可选 ERR_N，再写 EN 低、STB_N 高、STB_N 低。目的是先经过只听组合再回待机。若 STB_N 原已为高，写高不会产生上升沿。GPIO 配置阶段的瞬态取决于引脚初值和外部上拉，单看最后三次写入不能证明没有短脉冲。
2. 正常与待机之间切换时，顺序用于避开 01 组合。第二次写失败时禁止沿用旧模式。公共层置 UNKNOWN，板级根据供电条件决定何时重新 cfg。
3. 休眠请求后当前实现调用 udelay(60)。手册列出的保持时间为 20～50 µs。软件给出余量，主机只能证明调用参数。`udelay` 依赖已成功初始化并正在运行的 SysTick；该前置条件不由收发器驱动检查。保持期间若 Wake 置位或控制脚改变，芯片可能不入睡。INH 若控制 MCU 供电，不能假设延时结束后还能执行下一条指令。入睡前的存储、唤醒准备与停发必须提前完成。
4. 从软件记录的 SLEEP 请求 NORMAL，当前实现先写 STB_N 高，再写 EN 高。若电源曾关闭，需先确认供电、控制脚归属及控制器就绪，不能直接沿用断电前的对象状态。
5. 当前 GPIO 接口按逻辑值工作；`gpio_set_h` 和 `gpio_read_checked` 都应用 `invt`。因此这一版两个型号要求板级传入非反相、正确方向及安全初值的 GPIO 句柄，EN/STB_N 为输出、ERR_N 为输入。EVB 的 TJA1042 用非反相 `GPIO_DECLARE(GPIO_PP1, ...)`。驱动本身尚未校验以上前置条件，也不能把反相 ERR_N 的读值称为 raw 物理电平。
6. ERR_N 随模式及历史复用。待机时可表示唤醒，正常模式下可能指示唤醒源或总线故障，只听时可能反映上电或本地故障。切换模式后至少等 8 µs 再采样。当前读取函数不等待、不判断状态，也不清除故障。低电平仅表示当前选中的标志有效。具体解释按表 6 核对。

## 5. 失败语义与板级回退

```text
任一步启动失败 → bus->init(NULL) → 尝试回待机 → 本口仍为启动失败
```

| 出错位置 | 现行恢复路径 | 诊断含义 |
|---|---|---|
| STB 配置或首次置高失败 | UNKNOWN 时重新 cfg，缺少控制脚时仍无法配置 | 待机恢复成功仍为 PIN_ERROR |
| RX/TX 复用失败 | 已在 STANDBY，同模式不重写 STB | PIN_ERROR，不能放行该口 |
| 控制器 status 返回失败 | 已在 STANDBY，保留待机 | CONTROLLER_ERROR |
| STB 切到正常时写失败 | UNKNOWN，重新 cfg 尝试回待机 | 恢复成功仍为 PIN_ERROR |
| 恢复也失败 | 最终结果为 EVB_CAN_STANDBY_UNCONFIRMED | 不能声明该路已隔离。最终枚举会覆盖最初失败分类 |

bus->init(NULL) 在当前 CVM0146 路径用于屏蔽中断和撤掉旧回调，不能证明硬件复位或邮箱撤销。status 调用返回成功与总线无故障也要分开判断。必需口全部 READY 后 evb_can_init 才返回成功。空掩码不要求任一路就绪。可选口失败不必然阻止其他口，但若某个底层等待不返回，最终掩码判断也无法执行。

**当前回退只针对 EVB 的 TJA1042。** 已处于 STANDBY 时第一次请求成功返回；UNKNOWN 或 UNINIT 才能 cfg。当前实现不再请求 NORMAL；避免把此辅助函数直接用于 TJA1043 休眠路径。

```text
现行 TJA1042 启动失败处理
  ├─ 已知待机 → 结束回退，保留原启动错误
  ├─ 已知正常 → 只请求待机，IO 失败进入 UNKNOWN 后可再配置一次
  ├─ 未初始化或未知 → 尝试 cfg 一次，失败报告待机未确认
  └─ 不支持或意外状态 → 明确失败，禁止猜测性切换到正常
```

以上只适用于已绑定且供电有效的实例。没有控制脚时不能靠重试修复。若以后接入 TJA1043，睡眠中的故障处理由产品电源流程决定。现阶段保留基类的 cfg、set 两个操作和公共 get，不加入每路任务、锁、注册中心、诊断计数表或第二套模式缓存。

## 6. 证据边界与后续验证

- 主机测试 `scripts/tests/test_can_trcv.py` 编译真实 `can_trcv.h`、TJA1042/TJA1043 源码，只替换 GPIO/`udelay` 边界；覆盖入口检查、合法与非法转换、同模式 no-op、`UNSUPPORTED`、IO 后 `UNKNOWN` 与 `cfg` 恢复、两型号的引脚写顺序、TJA1043 Go-to-Sleep 保持时间和 ERR_N 读取。
- `scripts/tests/test_sys_runtime.py` 的板级启动夹具随新状态机调整：STB/RX/TX 失败后如果收发器已经是 `STANDBY`，不再重写 STB；只有状态不可信或 STB 配置本身失败时才走 `cfg` 重试。
- 以上为主机结果。12-24 归档亦有 EVB 四口就绪、正常收发及 TJA1042 待机恢复证据，见 [CAN 驱动实板记录](../../07-评审与验证/验证记录/board-test-2026-12-24-can.md) 与 [CB-3/4 记录](../../07-评审与验证/通信验收/CB-3-CB-4-收发缓冲拆分记录.md)；后者通过 Shell 直接切 STB，并不验证 `cantrcv_set` 的软件模式缓存。TJA1043 目前没有产品在使用，其引脚时序和 SLEEP 仍未在板上验证。

先前在工作区运行以下两组主机测试，共 4 项通过；本轮全量 Host 39/39 的归档见 CB-3/4 记录。后者包含板级启动、运行时和监测记录，不能全部算作芯片时序用例。当前组合Host41/41重新包含这两组，原生EVB与TurnLamp构建均0/0，普通TurnLamp CAN0周期线上发送窄项与恢复经双审，见[CAN 链路收口验收](../../07-评审与验证/通信验收/CAN链路收口验收.md)。这不能证明STB/TXD波形、独立模式转换、CAN2/3或TJA1043实际硬件。

```text
python -B -m unittest discover -s scripts/tests -p test_can_trcv.py -v
python -B -m unittest discover -s scripts/tests -p test_sys_runtime.py -v
```

| 下一次验证 | 需要检查的结果 |
|---|---|
| [状态机夹具](../../../scripts/tests/can_trcv_states.c) | 逐项核对禁用转换无写脚、同模式无写脚、UNSUPPORTED 保持原状态。TJA1043 分别让首次和第二次写失败，确认进入 UNKNOWN，失败读取不覆盖输出 |
| [板级夹具](../../../scripts/tests/evb_board_status.c) | 记录回退期间的**模式请求**和实际写脚两条轨迹，确认回退没有 NORMAL 请求。检查必需口和可选口分别失败、回退也失败及零掩码 |
| EVB TJA1042 | 同时观察 STB、TXD 和总线，覆盖上电、控制器失败、激活失败及恢复，确认复用切换前后没有意外驱动 |
| TJA1043 实际板 | 测 EN、STB_N、INH、ERR_N 和相关电源，覆盖保持期内唤醒、无唤醒、掉电重启和稳定后读取。未接出观察点时注明无法判定 |

以上待验内容并入[执行基线](../../06-开发与交付/UFM后续工作执行基线.md)的 C1 和产品电源条件项。既有测试通过不等于第 7 节其余提案已实施。

## 7. 后续设计与未完成约束

| 优先顺序 | 当前问题 | 最小改动及验收边界 |
|---|---|---|
| 1 | 已实现：`trcv_force_standby` 先请求 STANDBY，失败仅尝试 cfg，不再请求 NORMAL | 仍需验证待机请求失败及重新配置均失败的情况，软件成功不等同实际引脚回读 |
| 2 | init 只绑定句柄。两个必需脚缺失、同脚复用、错误方向及默认电平无法单靠指针检查排除 | 在板级声明或生成检查中验证引脚独占、控制脚方向和 ERR_N 输入。先核对原理图和 GPIO 初始配置，避免额外的每轮检查 |
| 3 | TJA1043 休眠可能被阻止，外部唤醒也可能改变实际模式 | 真实产品接入时先定义可观测证据和失效处理。不能确认时只发布“请求已完成”，不能据此放行整机断电 |
| 4 | [驱动 Makefile](../../../src/drivers/can_trcv/Makefile)在 CVM0146 任一 CAN 启用时将两个型号都列入构建 | 先看两产品 map 与链接裁剪。确有收益再由板级实例选择型号，避免为每路重复填写型号开关 |

### UJA1075（后续）

保留原有扩展方向。实际产品选用该 SBC 后，再确定 SPI 访问、供电和唤醒顺序。型号私有数据放入独立对象。若休眠依赖多轮应答，先评审同步接口是否适用，不能靠公共层长时间轮询掩盖差异。当前不新增驱动、管理器或预留字段。

## 附录 A：术语

**STB/STB_N**：待机控制脚；后者低有效。**EN**：运行模式控制脚。**INH**：可控制外部电源的输出。**ERR_N**：低有效且随模式复用的标志。**READY**：板级软件启动判定。**UNKNOWN**：控制访问失败后的软件状态，不等同某个实际物理模式。

## 附录 B：外部依据

- [AUTOSAR CP CanTrcv R24-11](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANTransceiverDriver.pdf)：模式转换与有意缩减的接口。
- [NXP TJA1042 数据手册 §7](https://www.nxp.com/docs/en/data-sheet/TJA1042.pdf)：STB 模式。
- [NXP TJA1043 数据手册表 5、表 6、§7.2](https://www.nxp.com/docs/en/data-sheet/TJA1043.pdf)及 [AH1014 应用笔记](https://www.nxp.com/docs/en/supporting-information/AH1014.pdf)：休眠请求保持时间、并发唤醒、INH 和 ERR_N。

### 与 AUTOSAR 的有意差异

- 状态模型对应 SWS §7.1、§7.2.1、`SWS_CanTrcv_00120`、`SWS_CanTrcv_00121`、`SWS_CanTrcv_00161`；UFM `UNINIT` 对应 POWER_ON/NOT_ACTIVE，三个活动模式对应 ACTIVE 子状态，UNKNOWN 表达无法确定。
- 当前接口是同步的：`cantrcv_set` 返回 OK 表示子类写操作已完成。没有 AUTOSAR `SetOpMode` 的异步 `CanIf_TrcvModeIndication` 回调。
- 只实现模式控制状态机；不实现 `CanTrcv_MainFunction`、唤醒标志/唤醒源 API、选择性唤醒、BusWuReason 和 DET 上报。失败通过具名返回码表达。
- AUTOSAR `CanTrcv_Init` 可配置初始 `SLEEP` 或 `STANDBY`；当前 `cantrcv_cfg` 固定进入 `STANDBY`，先让控制器初始化再允许 `NORMAL`。
- 没有 `CanTrcv_DeInit`；需要时再加回 `UNINIT` 的转换。
- AUTOSAR `GetOpMode` 返回检测到的实际模式；这里返回软件记录，模式操作发生 IO 错误后进入 `UNKNOWN`。单独读取 ERR_N 失败不改变模式记录。

## 附录 C：源码入口

- [基类](../../../src/include/ulp/can_trcv.h) `cantrcv_cfg / cantrcv_set / cantrcv_get`；[TJA1042](../../../src/drivers/can_trcv/can_trcv_tja1042.c)；[TJA1043](../../../src/drivers/can_trcv/can_trcv_tja1043.c) `tja1043_cfg / set / read_errn`。
- [GPIO 层](../../../src/drivers/gpio/gpio_ulp.c) `gpio_set_h / gpio_read_checked`；[时基](../../../src/drivers/time_cm4.c) `udelay`；[EVB 板级](../../../src/boards/cvm0146_evb/board_cfg.c) `start_can_port / trcv_force_standby / evb_can_init`。
