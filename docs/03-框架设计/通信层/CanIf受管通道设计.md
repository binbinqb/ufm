# CanIf 受管通道设计

**A0 实现说明 · 2026-12-25**。适用 opt-in Classic CAN / CVM0146 配置；本文只解释受管 CanIf 已实现的软件控制边界，本篇为 A0 阶段的实现说明，不代替后续 [A1 直通设计](CanSM-ComM受管直通设计.md)及 [A2 启动与旧责任隔离设计](CAN通道启动与旧责任隔离设计.md) 的各自软件和物理资格。默认产品仍使用现有 CanIf 入口。系统行为见 [通信与网络管理系统设计](../../02-系统设计/UFM通信与网络管理系统设计.md)，原路由、发送与队列设计见 [CanIf](canif.md)、[CanBuf](CanBuf设计.md)。独立验收证据归入 07-评审与验证/通信验收，不在本文重复或预称通过。

## 1. 职责与调用关系

~~~text
通道生命周期 owner（A1 后由 CanSM 承担）         产品/DBC
  bind → observable → attach → open_epoch         send / send_latest
                 │                                       │
                 ▼                                       ▼
  CanIf   ┌── 受管门/epoch 镜像/状态 ─────── TX 准入 → 原 TX 队列
          │         │                                      │
Driver ISR → receive → 原 SPSC RX 队列 → dispatch/fence → 路由回调
                    │                                      │
                    └─ status_run / TX 前样本 ──故障时关门并丢弃未提交 TX
~~~

- CanIf 负责自身 RX/TX 软件门、附着状态、epoch 镜像、队列及链路状态事实。只镜像 owner 传入的 token，不分配、新建或自行恢复通道周期。
- Driver/CanTrcv 保有控制器、收发器和邮箱真实行为；软件 detach、fence 与关门都不能证明物理停机、发送成功或 HW 邮箱清除。产品决定哪些业务数据需要失效，A0 不解析 DBC、NM 或诊断信号。
- 一次静态绑定，不加动态分配或通用设备管理；gate 和 RX 满事实使用已有标准锁自由 atomic_uint 机制，原 RX/TX 帧缓冲和路由存储保留。编译开关 CONFIG_CAN_MANAGED，仅在 CVM0146 + CanIf 下可选，默认关闭；关闭时不带受管字段/分支。

## 2. 身份、回调和门

| 分类 | 状态 | 实际含义 |
|---|---|---|
| owner | UNBOUND | 未绑定；不接受受管配置。 |
| | UNMANAGED | 原 CanIf 语义；`canif_init()` 按旧路径设置。 |
| | MANAGED | `canif_bind_managed()` 中显式指定；初始 CLOSED、未装 RX 回调，不查未配置控制器。 |
| attach | DETACHED / ATTACHED / ATTACH_UNKNOWN | 所有权撤销未证实即 UNKNOWN，禁止开门；它独立于状态可查询及 epoch。 |
| gate | CLOSED | 不接收、不路由、不接受或提交 TX；epoch_valid=false，已入队未提交 SW TX 清除。 |
| | RX_ONLY | 若当前 epoch 有效，允许 RX/route，TX 新准入与提交禁止，清除未提交 SW TX。保留同一有效 token，不代表硬件 listen-only。 |
| | FULL | 当前已通过资格验证；正常接收、路由、入队与提交。 |

受管入口 `canif_bind_managed` 全表验证后才初始化和注册，通道号与 bus 指针均不得重复、route 必须属于所绑定通道、跨通道不可共享可写 RX fence。混合表所有 gate 先 CLOSED，仅旧口装回调，均成功后才打开旧口。失败即按逆序撤销（含可能已留下回调的失败口）；撤销未证实则保留静态表、进入 binding_failed，门一直关闭，允许只读观察 UNKNOWN，不允许重新绑定/控制或残留回调入队。旧 `canif_init` 保留原路径。

## 3. 正常一次启动与业务停止

以 Host 单路模型为例，生命周期 owner 已独立证明旧 producer/硬件责任隔离（A0 不提供实际板级证明），并已完成 controller 配置：

~~~text
bind（未配置、DETACHED/CLOSED）
    └─ set_observable(true)
        └─ attach（读状态/代际基线，安装 IRQ 回调，仍 CLOSED）
            └─ owner 自行确认硬件启用
                └─ open_epoch(token,expected_generation)
                    ├─ port ingress fence 与 route fences 同一 head
                    ├─ 真状态 ERROR_ACTIVE + 代际匹配 + sticky=0
                    └─ 发布 FULL
                       ISR receive → SPSC 入队 → foreground dispatch
                       DBC send → SW TX 入队 → 状态复核 → Driver send
~~~

业务释放时 owner 先令 RX_ONLY，发送新请求被拒绝，TX 队列未提交项单独统计清除；是否允许接收后的业务数据更新由上层决定，不由 CanIf 判断。软件 RX_ONLY 若仍是有效 epoch，仅在真实状态、代际、无未处置故障等条件符合时恢复 FULL。若 CLOSED 则镜像 token 失效，直接重用上一镜像 token 会被拒绝；新的 token（0 也可合法回卷）和平台独立旧责任隔离证据才能重新发布 FULL。正常 detach 必须 CLOSED，且不以解除回调自动复位 SPSC；owner 必须另确认生产者和硬件责任。A0 不包含 CanSM 或真实停止逻辑。

## 4. 接口与失败边界

| 公共接口 | 成功含义 / 约束 |
|---|---|
| `canif_managed_set_observable(ch, configured)` | owner 说明控制器可查；取消可查仅在 DETACHED、CLOSED 后，清状态/代际已知标记。 |
| `canif_managed_attach(ch)` | 已可查并处于 CLOSED/DETACHED，读状态后装 IRQ 回调；失败撤销，不能确认即 UNKNOWN。 |
| `canif_managed_detach(ch)` | CLOSED 且无有效 epoch，撤销对应回调；不复位队列、不声明硬件停机。 |
| `canif_managed_open_epoch(ch, token, expected_generation)` | 已配置、附着且 CLOSED；arm 所有 fence 后最后独立真状态复核，符合条件才镜像 token、发布 FULL。 |
| `canif_managed_set_gate(ch, gate)` | CLOSED 无条件限制自身业务；RX_ONLY 要求有效 epoch；只有 RX_ONLY→FULL 可重新资格确认，不得凭清 sticky 从 CLOSED 恢复。 |
| `canif_managed_observe(ch, out)` | 纯读取：gate/attach/token+valid、上次状态/代际、SW pending、RX loss 和 TX discard；status_unknown 时不可解读 state；pending 不含硬件。 |
| `canif_managed_take_fault(ch, out)` | 只消费 sticky 发生事实，不重开、不生成新 token。 |

控制接口约定 OK=0，INVALID/STATE/IO 为负值；observe/take_fault 失败输出不改。受管状态在前台处理；ISR 只 acquire 门并推原 SPSC 队列。前台状态样本的 `STATUS`、`BUS_OFF`、`GEN_GAP` 任一事实导致立即 CLOSED 并锁存，代际已知后的变化即使状态已恢复 ACTIVE 也不能忽略。健康样本不自行清 sticky。运行中的 ERROR_PASSIVE 和普通发送错误不等同 Bus-Off；ERROR_ACTIVE 是新开门的资格。周期状态取样由产品调度，实际 TX 非空批次前另取样；不声称取样后物理状态不再变化。

RX fence 只判断 ISR 入队槽位跨越软件 head，不是线上的到达时间。增加 port ingress fence，使没有可选协议 fence 的路由也能挡住旧队列内容；`can_rx_pending()` 只用前台 tail 与 acquire head 判断软件非空。已通过 gate 的 ISR 仍可能拥有旧槽，不能并发重置。RX 满事实原子锁存；硬件溢出从 Driver 状态读取、保留共享 latch；两者独立于非法帧计数。未知或 loss 不证明 backlog 空。TX discarded 仅为已入软件队列、未提交 Driver 的项；原 send 结果语义及队列结构不变。

## 5. 文件与演进

- 公共控制接口：`src/include/ulp/canif_managed.h`，不依赖私有 CanIf 或板级头。
- 绑定、gate、fence、状态：`src/mid/canif/canif.h/.c`；软件 pending：`can_buf_rx.h/.c`；选择开关：同目录 `Kconfig`。
- 下一阶段 A1 才接入独立 ComM/CanSM 和 Demo 受管 preset；实际首次启动与物理旧邮箱隔离、实际停机、低功耗仍待硬件边界证明。不改 SDK/reg，不由 A0 推断进入 NO_CONFIRMED。
