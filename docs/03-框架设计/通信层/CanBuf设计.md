# CanBuf：只把整帧存储从 CanIf 分开

## 1. 定位与边界

CanBuf 只解决“帧存在哪里、位置何时能重用”。RX 与 TX 的存储现已拆成两个独立模块：`can_buf_rx` 是一个中断生产、一个前台消费的整帧队列；`can_buf_tx` 是仅前台访问的待发请求队列，CanIf 按发送意图选择追加或刷新入口；具体同键屏障由 `can_buf_tx` 执行。本篇解释为什么二者不能用一个通用字节 FIFO 代替，验收边界与未验项集中在 §6～§7。

```text
接收：Driver → CanIf 验帧/取时 → CanBuf RX → CanIf 选路 → 协议
发送：协议   → CanIf 检查/排队 → CanBuf TX → CanIf 调用 Driver → 硬件邮箱
                               ↑
                     CanIf 选择发送意图，can_buf_tx 执行对应队列操作
```

| 谁做决定 | 决定的内容 |
|---|---|
| RX 缓冲 | 能否完整存入帧和原始时刻 |
| CanIf | 接收边界、协议归属、端口状态、每轮预算和统计 |
| Driver | 这个邮箱当前是否接手本帧 |
| 产品 | 周期状态可否更新，一次性事件何时产生 |

## 2. 一次完整走查：一个槽，两份连续电压

用 TurnLamp 的 CAN0 标准数据帧 **0x183/DLC8**。该产品每 50 ms 发布电压。为观察队首行为，取**容量 T=1 的 Host 边界配置**与以下两份合法字节演算；真实产品配置为 T=4。

| 顺序 | 前台发生的事 | 槽 0 此刻的内容 |
|---|---|---|
| 1 | 周期适配调用 `canif_send_latest` | `87 13 2D 0F 00 00 00 00`：4999、3885 mV |
| 2 | `canif_tx_run` 读槽 0，Driver 返回 BUSY | 这次 `first=0, pending=1`，等到下轮 |
| 3 | 下一份同键周期值到达，右电压从 3885 变成 3886 mV | 整帧原位更新为 `87 13 2E 0F 00 00 00 00` |
| 4 | 下一轮 Driver 返回 OK | Driver 接手新值，`pending=0, submitted+=1` |

**保留的是位置，不是上一轮的字节。** 同一槽里存周期“最新值”时，这正是所需行为。若第 1 步改为一次显式事件，槽 0 必须保留事件的原值，见 §5。这里模拟的是 Driver 返回序列，不是把历史总线抓包当成邮箱忙的证据。

## 3. 状态机：两个不同的交接

```text
当前 RX，一端只写 head，一端只写 tail：
  ISR：由 head 算 next → 获取 tail → 比较 next 与 tail
                                     ├─ 相等：已满，拒新，不写槽（①）
                                     └─ 不等：写帧和时间 → 发布 head
  前台：获取 head → 有帧才复制帧、时间、旧槽 → 发布 tail → 该槽可复用

当前 TX，全部运行在前台：
  空 → 追加 → 有待发项 ── 驱动 OK ─────→ 去掉一项
                 ├───── 驱动 BUSY ─────→ 留在原位（②）
                 ├───── 同键周期刷新 ─→ 改内容，位置不动
                 ├───── 硬错 ─────────→ 去掉一项并报告（③）
                 └───── 本路离线 ─────→ 软件待发归零（④）
```

RX 完整的原槽走查、帧龄及 fence 由[当前 RX 实现说明](CanIf接收队列设计.md)维护。本篇关注约束：帧与时间必须成对，空和满要可区分，取出后要带回该帧占过的物理位置。

## 4. 现行接口、数据与资源

| 所有者 | 数据或接口 | 寿命／单位 |
|---|---|---|
| RX ISR | `can_rx_push(buf,msg,received_ms)` | 帧与原始 uint32 毫秒组成一项（0 合法） |
| RX 前台 | `can_rx_pop(buf,msg,received_ms,slot)` | 输出给前台局部变量，返回的 slot 是旧 tail |
| CanIf | `can_rx_position` 的结果 | 路由重开时的一次下一写槽快照，不是占用深度 |
| TX 缓冲（前台） | `frames[T]`、`latest[T]`、`first`、`pending` | 已排帧从追加到驱动接手、明确拒绝或离线清除 |
| TX 缓冲（前台） | `can_tx_push_latest` | 从队尾向前按 ID、IDE、RTR 比较，数据/DLC 不参与键 |
| Driver | `port->bus->send(msg)` 借用 | 借用期止于本次调用返回 |

CVM0146 的 `can_msg_t` 为 16 B。RX 采用 N+1 个物理槽、两个 4 B 位置及每槽 4 B 时刻，N=4 是 108 B、N=32 是 668 B。TX16 的帧、标记及两个计数共 280 B，TX4 为 76 B。连同状态和回调，CB-4 隔离对比中 EVB 每路 1000 B，TurnLamp 232 B，较拆分前均未增加。

## 5. 失败语义与反例

| 出口或输入 | 应观察的现有行为 | 错误实现的后果 |
|---|---|---|
| ① 满队，新的同毫秒帧 B 被拒 | 因未发布新槽，原边界保持等待 | 旧命令可能在重开后重新控制输出 |
| ② T=1，普通事件 A 忙，随后到同键周期值 | 普通事件保留原字节等待下轮提交 | 把所有同 ID 帧都替换会吞掉一次显式请求 |
| 周期 A1、事件 A、周期 A2 | 三者保留，A 的事件是屏障 | 跨事件合并会颠倒该 ID 的值与事件含义 |
| 周期 A1、事件 B、周期 A2 | A2 更新 A1 原位，B 保留 | 把异键事件也当屏障会无故塞满队列 |
| 相同数值 ID 但 IDE 或 RTR 不同 | 作为不同的键分别处理 | 标准帧可能冒充扩展帧，或数据帧冒充远程帧 |
| ③ 驱动硬错 | 注册回调时先复制原帧，再移除队首并同步调 `tx_failed`；回调不得再入队 | 留存指针或在回调内重用槽，会把新帧错报成原失败帧 |
| ④ Bus-Off／状态读取失败 | 按软件清空数计丢弃，不逐帧调用 `tx_failed` | 已经被硬件接手的帧仍可能上线 |

满队也要先找可更新的同键周期槽。驱动忙是“手上这个槽还不能交”，入队忙是“新请求未被接纳”，两者不能共用一份成功统计。

## 6. 证据边界

| 已实现（当前工作树） | 设计目标 | 未验证 |
|---|---|---|
| CB-2/2.1：`can_buf_rx` 只管 RX 存储，标准无锁原子与编译容量检查已实现，目标静态资源已验证 | 保持帧/时间/原槽与 fence 合同 | 当前实板 ISR/前台耗时及栈水位 |
| CB-3：`can_buf_tx` 保存 TX 并执行同键替换；CanIf 持有忙保留、失败通知与统计 | CB-4 双审完成；普通TurnLamp CAN0周期TX与恢复窄项已验，Git提交待 | 本版RX功能、其他物理口与硬件在途边界 |
| 两目标使用不同的静态容量 | 不增加每路 RAM，不增加普通路径复制 | 最坏执行时间；硬件 MB 覆盖的独立计数（C2 开放项） |
| EVB 探针镜像实测：栈最大 1396/2048 B、RX ISR 最大约 52 µs、软件 RX 满只计 `rx_drop`、MB 覆盖经 CODE=0x6 观测 | — | 仅对已测镜像与负载成立 |

| Host 与目标编译 | 证据边界 |
|---|---|
| 旧 CB-2 三档 RX（含双线程及反例）；Code +240/+208 B | [RX 基线档案](../../07-评审与验证/通信验收/CB-1至CB-2接收队列基线.md)，非当前 TX 拆分 |
| CB-3/4 归档：RX/TX 边界与通信回归；EVB/TurnLamp 0 错误、0 警告，Code +624/+500 B，RO/RW/ZI 不变 | [CB-3/4 对照及 EVB 板测](../../07-评审与验证/通信验收/CB-3-CB-4-收发缓冲拆分记录.md)；工程清单经隔离补齐，不覆盖仓库直接工程 |

以上为不同基线的实测，不能相加。已有函数签名可沿用，但通道结构成员和布局已改变，旧对象需要重编，不承诺 ABI 兼容。

## 7. 验收顺序与当前状态

**2026-12-24：** 工作树按本节方案拆出 `can_buf_rx` 与 `can_buf_tx`；Host 单测、EVB/TurnLamp 双目标 MAP 对比及 EVB 功能/双路负载/离线恢复板测已完成；随后在候选同源探针镜像上补测栈水位（最大 1396/2048 B）、ISR 执行时间与到达间隔、强制 RX 满（`rx_peak=32`、`rx_drop` 独立计数）与强制 MB 覆盖（CODE=0x6，`rx_drop`/ESR 事件为 0），并在普通候选镜像复核软件满队只增加 `rx_drop`，见[CB-3/CB-4 记录](../../07-评审与验证/通信验收/CB-3-CB-4-收发缓冲拆分记录.md)。这些是早期拆分镜像证据，不是当前版时延/栈水位。随后CB-2.1标准原子迁移双审、组合Host41/41、双原生目标0/0、普通TurnLamp CAN0周期TX与恢复窄项已完成，见[收口验收](../../07-评审与验证/通信验收/CAN链路收口验收.md)。Git提交仍待；硬件MB覆盖仍无独立计数，本候选未重测ISR/前台耗时及栈水位。

### 7.1 先完成 Driver 的 C1/C2

首先确认启动就绪、接收邮箱读取边界、发送结果和离线后的硬件归属。当前 CB-3 及CB-2.1已实现，软件与窄项产品实板结果已独立归档；在途帧、异常DLC、真实执行时间等剩余限制不得据此关闭。此拆分不修改协议、工具生成物或厂商 SDK/reg，也不新增任务、锁、堆或产品配置开关。

### 7.2 CB-2.1：保留原槽，仅整理同步

当前 `can_buf_rx` 已移除旧 `<limits.h>` 与 GNU `__atomic_*` 调用，使用标准 `<stdatomic.h>` 及 `atomic_uint`。编译门槛检查 `ATOMIC_INT_LOCK_FREE==2` 与32bit位置/存储，不新增适配层。双方停稳后初始化；本端唯一写位置 relaxed，读对端位置 acquire，发布本端位置 release。ISR写完帧及时间再发布head，前台复制后再发布tail；TX仍仅前台访问。GCC/ARMClang在当前严格C99设置均支持该原子接口，不能外推为所有C99编译器支持。

| 必须成立的顺序 | 防止的错误 |
|---|---|
| 写完帧和时刻 → release head → acquire head → 读槽 | 新帧配上一次的时刻 |
| 读完槽 → release tail → acquire tail → 复用槽 | 消费者复制到半截时被覆盖 |

现有 IRQ 屏蔽接口与这一契约不同。仅靠 volatile、单条屏障或 Host 空 IRQ 桩均不能同时证明编译器/处理器顺序与线程安全。工具链不支持经验证的无锁位置访问，应在编译期明确失败，不隐藏加锁或默默退化。

**验收判据：** 以同一基线跑容量 1/3/4/5/32，拒绝 0、负数和 N+1 不可表示；校核位置宽度、自然对齐、数组尺寸与 lock-free 条件。两真实 Host 线程验完整帧、时刻 0/回卷和原槽；用 N=1 将满拒新和 fence 合在一次场景。两产品实际编译模式下查目标反汇编无隐藏库调用。本次专项真双线程容量1/4/32、每档160000帧×3轮，共144万帧；编译门槛负例及当前目标对象证明无隐藏atomic运行库调用，四函数静态大小合计222B、RO32B且无新增静态RAM。详见收口验收；不是新候选线级时延/栈水位。

### 7.3 CB-3：已分离单前台 TX 存储

现行私有接口：`can_tx_init`、`can_tx_push / can_tx_push_latest`、`can_tx_peek`、`can_tx_pop`、`can_tx_clear`。追加、原地更新、满分别返回；CanIf 仍持有路由、结果翻译、峰值和失败回调。只保留一个真实深度；Shell 如需读取，经 CanIf 只读入口，不依赖内部布局。

```text
现行 canif_tx_run 的同级步骤（不是一串直接调用）：
  peek 当前队首 → bus->send → 观察结果
                              ├─ BUSY：不用 pop，换下个通道
                              ├─ OK：pop，submitted++
                              └─ 硬错：若要回调，先保存原帧 → pop、计数 → 同步通知
```

`peek` 只到队列下次变化前有效。空 pop 返回失败且计数不变；clear 返回丢弃条数。仅在错误且有回调时保存一次额外副本，普通发送不付复制成本。登记的失败回调仍不得再入队；主动复用原槽的反例只测寿命，不开放重入。

**验收：** 分档 TX=1/4/16。验证 §5 同键/异键/格式屏障、T=1 两种忙、恢复前离线、空 pop、回调原帧、离线不增加逐帧回调数、忙计时跨零。保留产品原签名及提交含义，Shell 和测试改用可观察行为，不为测试开放 first。

### 7.4 CB-4：成本与板测

以相同存储基线和编译选项重建两目标，比对 Code/RO/RW/ZI、通道对象大小及静态调用链；两位审查者分别核功能与编码/Doxygen 后交叉核结果。独占可恢复的 EVB 检查双路公平、RX 满与驱动覆盖的独立计数、ISR 延迟/栈余量与忙恢复；和存储测试分时。没有实测就保留空栏。

## 附录 A　术语

**N/T**：对上层承诺的 RX/TX 可用槽数。**原槽**：弹出前占据的物理位置。**同键**：同一通道且 ID、IDE、RTR 全同。**窥视**：借当前队首，不消费。

<a id="ref-compare"></a>
## 附录 B　外部对照：哪些机制值得用，哪些成本不值得付

**这些是源码选型依据，不是 UFM 正文的依赖。** 先比较静态位置所有权与发布方式，再比较实际 CAN 项目的入队、路由、提交边界。仅最后的 LFRB 部分含隔离适配实验。

### B.1 固定槽与发布顺序

**[LwRB 3.2.0 · write_ex / read_ex / peek / skip](https://github.com/MaJerle/lwrb/blob/v3.2.0/lwrb/src/lwrb/lwrb.c)**

- 取：外部静态存储、读写位置各有其主、短接口。按完整单位写成功才发布。

- 不取：缺省字节流可部分写，WRITE_ALL 才拒绝半写。此版本 get_free/get_full 相关位置读取使用 relaxed，不能从 API 名称推得 UFM 所需的双向 acquire/release 契约。不复用字节跨尾拼包、事件、DMA 或覆盖接口。

**[Quantum Leaps LFRB 4.0.2 · put / get](https://github.com/QuantumLeaps/lock-free-ring-buffer/blob/eff2f1031e7d0372a7871c24e7215c8444f159e0/src/ring_buf.c)**

- 取：空一槽。写本端位置只由本端推进。两方向的发布/获取对称，既防读半帧，也防复用太早。

- 不取：原接口没有首个新槽、弹出原槽及成功入队时的深度快照。按值传大元素未必轻，隔离测量见 B.3。

**[Linux 6.12 · circular buffers](https://docs.kernel.org/6.12/core-api/circular-buffers.html) / [typed kfifo](https://github.com/torvalds/linux/blob/v6.12/include/linux/kfifo.h)**

- 取：文档区分观察者与位置所有者、先写数据后发布。从同一次对端快照估算峰值。kfifo 表示固定类型元素。

- 不取：内核内存模型和屏障不能作为普通 C Host 的同步证明。静态 kfifo 要求至少 2 个且 2 的幂。不引入内核宏，也不把实际容量 1/非 2 幂补成另一份接口。

**[Zephyr typed SPSC · acquire/produce、consume/release](https://github.com/zephyrproject-rtos/zephyr/blob/41d10b59730406bbab4ca9f1fbbe9e96aafb4966/include/zephyr/sys/spsc_lockfree.h) / [4.3.0 字节 ring](https://github.com/zephyrproject-rtos/zephyr/blob/v4.3.0/include/zephyr/sys/ring_buffer.h)**

- 取：申请到位置与完整发布、读取与归还是四个不同动作。内部实现要有这种顺序。

- 不取：typed SPSC 使用幂次容量/逻辑位置及系统原子接口。不能把全槽满时相等的物理读写位置当 UFM 的启用边界。不引入 RTOS 消息队列或暴露成对 claim/finish 给产品。

**[TinyUSB 0.19.0 · tusb_fifo](https://github.com/hathach/tinyusb/blob/0.19.0/src/common/tusb_fifo.h) / [RT-Thread 5.2.2 · ringbuffer](https://github.com/RT-Thread/rt-thread/blob/v5.2.2/components/drivers/ipc/ringbuffer.c)**

- 取：TinyUSB 区分元素大小、窥视、是否允许覆盖，以双倍深度的位置空间区分满空。RT-Thread 用镜像相位区分满空，把强制覆盖另起名字。

- 不取：不采纳“满则推进读端”，也不允许半帧写入。两者的全槽方案若只保留物理槽号，都会丢掉区别代次所需的信息。USB FIFO 的 volatile 索引不是 Host 线程同步契约。

**[NuttX 12.8.0 · circbuf_peek / skip](https://github.com/apache/nuttx/blob/nuttx-12.8.0/libs/libc/misc/lib_circbuf.c) / [RIOT 2024.10 · tsrb](https://github.com/RIOT-OS/RIOT/blob/2024.10/sys/tsrb/tsrb.c)**

- 取：“看队首”与“消费队首”分开，正适合驱动返回 BUSY 时不 pop。

- 不取：不照搬字节搬运、越界策略或平台 IRQ 临界区。Host 将关中断变成空操作不能保护两个真实线程。

**[FreeRTOS Kernel 11.2.0 · stream_buffer.c](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/V11.2.0/stream_buffer.c)**

- 取：message 模式先写长度和内容，最后才发布 head：一次可见事务的思路。

- 不取：CAN 帧本身定长，不能再付可变长前缀、任务通知、等待者和唤醒的代价。不把 stream 的部分写语义给 CAN。

**[Concurrency Kit 0.7.2 · ck_ring](https://github.com/concurrencykit/ck/blob/0.7.2/include/ck_ring.h)**

- 取：单写者分工、保留与发布分离适合说明所有权。

- 不取：多核缓存行填充、架构原语和容量幂次约束不适合这里。若照空一槽且物理容量取 2 的幂，为保留可用 32 须至少 64 个物理槽并另限容量。

**[Linux SocketCAN BCM 6.12 · 周期与一次发送](https://github.com/torvalds/linux/blob/v6.12/net/can/bcm.c)**

- 取：周期数据“更新现值”不同于显式事件“发送一次”。

- 不取：SocketCAN BCM 不是 UFM 同键屏障算法的出处，不移植 skb、套接字和定时器。

### B.2 五个 CAN 项目的实际动作

**ZephyrECU-main**（can_if.c 文件 SHA-256 前缀 `161908b1d677`）。`components/can_if/src/can_if.c:83–129,265–319`；`components/can_comm/generated/can_cfg.c:3–10`、同组件 `src/can_scheduler.c:44–72`、`src/can_comm.c:69,125`

- 源码动作：RX 中断把整帧以 K_NO_WAIT 交给静态消息队列，满有计数，前台分发。TX 区分提交、异步完成、完成错误，采用共享的单在途门。生成表区分周期/事件/混合，调度器设置 pending/trigger，遇 −EAGAIN 还原；解码注册在通信上层。

- UFM 取舍：借用分层和可观察结果，不移植内核队列，不限制 UFM 所有通道共用一项在途。DBC/生成器可出静态描述；产品调度决定何时请求，CanBuf 只接纳/替换已提出的请求。没有驱动完成事件就不生成“已发送”反馈。

**XMen**（`a226845139ee`，CanIf SW 2.3.0）。`BSWCode/CanIf/src/CanIf_Internal.c:284–341,394–445`、同目录 `CanIf.c:1749–1774`

- 源码动作：按 TxPduIndex 查旧/空槽；调度挑 CAN ID 数值最小者，驱动 CAN_OK 才释放。RX 从 HRH 映射 PDU 后检查 DLC。此快照 Drivers 目录只有 .gitkeep。

- UFM 取舍：借“驱动接手才释放”和队列外校验；不采用按所有同 PDU 覆盖或最小 ID 优先。UFM 显式事件仍按 FIFO，周期只按 §5 的同键屏障更新。静态 CanIf 代码不是硬件测试。

**as-master**（CanIf.c 文件 SHA-256 前缀 `1328151bcfdc`）。`infras/communication/CanIf/CanIf.c:429–446,501–519`；`tools/generator/CanIf.py:110,143,202–230`

- 源码动作：RX 有池块才复制入队；池耗尽走当前调用上下文直接派发，可能绕过之前排队的旧帧。所查 TX 路径先摘出队首再尝试提交，失败分支未见放回。生成器可形成 PDU/HOH 配置。

- UFM 取舍：UFM 满时必须**拒新且可计数**，不从 ISR 直接回调旁路。驱动 BUSY 必须保留原队首；生成静态绑定不等于替运行期报告成功，模拟链路也不等于实板。

**HaloOS 通信组件**（`7c7151b58bdf`）。相对 `vcos_components_communication` 的 `net_dev/canif/src/canif.c:35–100,130–154,1191–1245,1320–1351`

- 源码动作：replace_or_add 接受 replace_allowed，但该分支未利用它做替换，实际为 FIFO。取出 sdu 指针后推进读位置、减队深；另有 HRH/通道/接收校验，bus-off 按控制器清 TX、置 offline 再通知。

- UFM 取舍：借按通道隔离的故障处置；不把“函数名有 replace”当成周期语义，不把已出队槽指针当成稳定数据。明确替换用例、busy 前 peek、失败回调寿命。

**ardep**（`1c8636e4cc3a`）。`include/ardep/can_router.h:14–22`、`lib/can_router/can_router.c:16–44`

- 源码动作：路由是 from/to/filter 静态表，匹配后直接调用 Zephyr 非阻塞发送，观察到的 TX 回调为空。项目虽有 lin2can，该转发路径没有独立 CanBuf。

- UFM 取舍：静态路由表便于生成和审查；不把空完成回调视为交付证据，也不把桥接转发方式当成 UFM 的 RX 队列或发送调度。

补充索引：XMen 的 CanIf.h:173–178、CanIf.c:541–548、CanIf_Functional.rst:169–172；ZephyrECU can_if.c:34,88–103；as CanIf.c:329–335,356–379。仓内旧 circbuf.c:82–108 允许满覆盖旧数据；lwrb.c:321–351,518–537 的查看与消费可分开。两份旧实现均不直接提供所需整帧、成对时间与原槽。

### B.3 最接近的整帧适配：试过什么

查看 [4.0.2 固定提交](https://github.com/QuantumLeaps/lock-free-ring-buffer/commit/eff2f1031e7d0372a7871c24e7215c8444f159e0) 的 [头文件](https://github.com/QuantumLeaps/lock-free-ring-buffer/blob/eff2f1031e7d0372a7871c24e7215c8444f159e0/src/ring_buf.h)与实现，再用隔离的整帧原型对照同一 CB-2 基线。项目保留 MIT 声明，仅作对照；没有把第三方源码或原型放入 UFM。

- 原版默认元素为 1 字节，接口按值入队、返回布尔值；使用 `_Atomic(type)`。Host GCC 与目标 ARMClang 在严格 C99（pedantic 且警告作错误）下都未通过原头文件；二者在 C11 模式可编译，原版字节 FIFO 在 Host 跑通。**未切换 UFM 工程标准。**
- 为提供完整帧＋到达时刻、同快照的入队深度、pop 旧槽及 head 快照，改动了上游两文件共 **+25/−3 行**，尚不含 UFM 薄适配；改用两编译器实际提供的原子类型别名。由此可跑，但不再是“拿来就用”。
- 同一适配在 Host 重放 RX/TX 容量 1/1、4/4、32/16 的 CanIf 金样（TX 未换实现），包括满丢新、时间 0 和跨圈边界；RX 三档接口边界通过。两个真实 Host 线程按每档 100001 帧比对完整数据、时间、顺序和原槽，均通过。不是实车或 EVB 测量。

| Cortex-M4 / ARMClang 单独对象：CB-2 → LFRB 薄适配 | RX4 | RX32 |
|---|---:|---:|
| 每通道 RX 对象 sizeof（B） | 108 → 112 | 668 → 672 |
| 选定 RX 热路径函数对象代码合计，-O0（B） | 440 → 840 | 462 → 840 |
| 同一范围，-Oz（B） | 168 → 360 | 190 → 360 |

-O0 的 push 本地栈：原 48 B，适配入口 72 B，进入底层 put_count 又有 56 B 本地栈；pop 为原 48 B、适配入口 56 B、底层 get_at 36 B。以上不是全固件链接差、实际最坏栈或 ISR 周期。结论仅限这套整帧适配：**吸收其正确的索引交接，不把额外指针、包装层和按值临时对象变成量产依赖。**

**同步探针（不属于以上原型的验收）：** GCC 与 ARMClang 在当前严格 C99 编译设置接受标准头给出的原子类型别名和显式内存序，报告无锁。Cortex-M4 反汇编见 acquire 为 load 后 DMB、release 为 DMB 后 store，未见外部 atomic 调用。标准 C11 才提供原子，不能外推为 ISO C99 通用能力；仍须查整机对象和最终链接。

## 附录 C　精确索引

| 事实 | 复核入口 |
|---|---|
| RX 容量、同步、交付原槽 | [can_buf_rx.h](../../../src/mid/canif/can_buf_rx.h) 12–57、[can_buf_rx.c](../../../src/mid/canif/can_buf_rx.c) 24–81 |
| TX 追加、同键替换、屏障、查看与清空 | [can_buf_tx.h](../../../src/mid/canif/can_buf_tx.h)、[can_buf_tx.c](../../../src/mid/canif/can_buf_tx.c) |
| CanIf 中的 TX 结果翻译、接手与错误回调 | [canif.c](../../../src/mid/canif/canif.c) 的 `queue_tx`、`canif_tx_run`、[回调约束](../../../src/mid/canif/canif.h) |
| 现有监视入口、白盒断言 | [comm_cmd.c](../../../src/tasks/cvm0146_evb/comm_cmd.c) 的待发统计、[canif_faults.c](../../../tools/can_dbc_tools/tests/canif_faults.c) 220–294 |
| 标准约束、容量与质量门槛 | [通信框架详细设计](../../02-系统设计/UFM通信框架详细设计.md) §5.4–5.6、[编码规范](../../04-工程规范/coding.md)、[执行基线](../../06-开发与交付/UFM后续工作执行基线.md) |
| 当前候选的测量条件 | [CB-1/CB-2 接收队列基线](../../07-评审与验证/通信验收/CB-1至CB-2接收队列基线.md)，第二候选、[C1/C2 审查](../../07-评审与验证/通信验收/C1-C2-CAN驱动可靠性评审.md) |
