# CanSM / ComM 受管直通设计

**A1 实现说明 · 2026-12-25**。基于 A0 的 opt-in CanIf 控制面，增加每路 ComM 请求仲裁、CanSM 生命周期和 EVB Body Demo 的无 NM 直通场景。上层约束见 [通信与网络管理系统设计](../../02-系统设计/UFM通信与网络管理系统设计.md)，底层控制见 [CanIf 受管通道设计](CanIf受管通道设计.md)。原 [CanSM/CanNm/ComM 设计目标](CanSM-CanNm-ComM设计.md) 涉及后续 NM 及诊断，本篇仅解释 A1 实现，未声称已实现 CanNm、UDS keep-alive、真实控制器重开/停止或休眠。

后续 [CAN-10](CAN分阶段设计/CAN-10-收发器与受管通信协同.md) 增加 com_m_get_access 权限查询及隔离结果。本文保留 A1 阶段说明。

## 1. 一条通道中谁负责什么

~~~text
产品 APP / POWER ── request / allow ──▶ ComM（用户位 + 独立许可）
                                    │ 只读快照
                                    ▼
前台 comm.c ── prepare / finalize ──▶ CanSM（phase / owner epoch）
    │                               │      │
    │ DBC RX/TX enable、失效、fence  │      └─ 固定版级角色 3 个
    ▼                               ▼            │
DbcComm ↔ RTE ↔ body_app        CanIf 控制面   Host fake 或 EVB
                    │               │
             board_io_apply     Driver / CanTrcv
~~~

- ComM 只聚合每路请求和产品许可，不控制硬件，不持有实际通信状态。“想通信”与“允许通信”不同。
- CanSM 持有每路生命周期和语义 epoch，负责唯一停机提交与恢复资格；实际有效 gate 来自 CanIf。CanIf 即时 fail-closed 并锁存事实，不能用另一个缓存覆盖。
- 产品 comm.c 根据当前请求、许可和有效 FULL 判断业务权限，负责 DBC/RTE 的失效及路由 fence；CanSM 不解析业务报文。APP 负责实际产品权限及输出，包括 CAN1 权威控制范围，不把静态策略放进通用 CanSM。

### 1.1 配置和实际产品范围

A1 的试点是 `configs/evb_body_demo_managed.config`，选择 `CONFIG_CAN_MANAGED=y`。CAN0、CAN1 使用 500 kbit/s（`CAN_CFG_DEF`）、各自原 RX/TX 容量 8/8；静态 CAN 配置/CanIf 路由、ComM 与 CanSM 的两组 channel/bus 身份必须一致。CanSM 的 100 ms stop_budget 是假板事务模型预算，不是实板可承诺的退出时间。旧预设不选受管分支，仍执行原 `evb_can_init(3U)` 和普通 DBC 入口；新 preset 使用独立输出，原 9 帧 DBC 与生成文件不改。

两个受管模块各自一次绑定，所有 config/storage 数组由产品静态供给；先软件绑定 CanIf，再逐级验证 channel/bus 及数量（`canif_managed_count()`）。错绑、重复、漏配、无受管记录直接拒绝。CanSM 的 CHECK 同时校验板级物理身份，无 GPIO/IRQ/控制器操作。模块未使用动态内存，不增管理器、PduR、NM 或诊断对象。

## 2. ComM：请求的聚合

`src/include/ulp/com_m.h` / `src/mid/com_m/com_m.c`：

| API | 作用 |
|---|---|
| `com_m_init(cfg, ports, count)` | 核对静态身份，初始化 requested_users=0、allowed=false。 |
| `com_m_request(ch, user, requested)` | APP/POWER 用户置或清自己的位；重复请求幂等。各用户一个前台写入者，不在 ISR 改请求。 |
| `com_m_allow(ch, allowed)` | 产品许可独立修改，不删除其他用户请求。 |
| `com_m_get(ch, &view)` | 返回用户位图、OR 后 requested、allowed；不缓存 gate 或实际物理状态。 |

短例：APP 请求 CAN0、POWER 也请求，requested=true；APP 释放后 POWER 位仍置，requested 仍为 true。最后一个用户释放，或产品关闭 allowed，即使有人仍请求也停止新业务。许可恢复后，如果旧请求仍在且期仍有效，CanSM 有条件地恢复；不是必须重新发请求才可用。本轮真实 EVB 未接具体网络/电源唤醒输入，请求初始全部关闭；Host 通过真实 com_m_request/allow 入口刺激，不直接写模块字段。

## 3. CanSM：通道生命周期

`src/include/ulp/can_sm.h`、`src/mid/can_sm/can_sm.c`。prepare / finalize 是前台进度函数，0 表收到合法调用并处理，并不等价于成功启停；取实际门和 owner 相位使用 get。

| phase | 默认实际门/有效期 | 行为 |
|---|---|---|
| NOT_READY | CLOSED / invalid | 静态绑定后尚未取得证据，无需求则不调板级 START。 |
| STARTING | CLOSED / invalid | 检查并消费 COLD_PROVEN（首次）/OLD_ISOLATED（确认停后），配置可查、回调附着、启用及最后独立状态资格。 |
| AVAILABLE | FULL / valid | 业务仍要求 requested && allowed；实际故障由 CanIf 先关门，CanSM 消费后失效。 |
| STOP_PENDING | RX_ONLY / valid | 已停止新 TX/业务 RX，等待可逆准备；有新有效请求可撤销准备，同一 epoch 恢复需资格复采。 |
| STOPPING | CLOSED / invalid | 已确认跨过不可逆提交点，随后只能 POLL 同一事务，不能因需求恢复而重开旧期。 |
| STOPPED | CLOSED / invalid | 板级实际确认停止且软件回调解除、状态不可查、旧 sticky 消费；仍不是整机休眠。 |
| FAULT_UNKNOWN | CLOSED / invalid | 未知启动/回调/硬件/事务故障，A1 不自动反复 init 或恢复。 |

phase 表描述正常完成状态；`can_sm_get()` 读取 CanIf gate 并与 owner valid 联合，CanIf 先发现故障时可以早于 phase 刷新观察到 CLOSED。STOPPED 的物理终止语义只取决于真实板级证据和完成该阶段的清理，不能把逻辑无请求或 gate CLOSED 冒充。

### 3.1 首次启动和安全回开

~~~text
NOT_READY（首次）或 STOPPED（再请求） + 请求 && 许可
    → can_sm_port_prepare(START)
       首次只接 COLD_PROVEN；再启动只接 OLD_ISOLATED
    → CanIf set_observable(true) → attach(CLOSED)
    → 保存实际 bus_off_generation
    → can_sm_port_enable
    → CanIf open_epoch(epoch+1, expected_generation)
       同一 RX head 装 fence；最后实际 ERROR_ACTIVE/代际一致/sticky 复采
    → epoch 成功有效，AVAILABLE + FULL
~~~

owner 只在成功开放新期后更新 epoch；ERROR_PASSIVE 不符合开放资格，但非首次的正常运行中不等同 Bus-Off。状态变化/无法读状态/短 Bus-Off 代际变化须先失效；即使下一次样本恢复，旧业务不能复活。失败时保留 CLOSED/FAULT_UNKNOWN，尝试解除已确认附着的软件回调，不伪造物理停机。A2 才建立旧 HW 邮箱、producer、中断、状态采样安全边界的实证恢复。

### 3.2 停止与撤销

~~~text
AVAILABLE ──无实际需求──▶ STOP_PENDING/RX_ONLY
                              │ 新有效需求/活动
                              ├─ 已开始准备 → ABORT/RESTORED → 资格复查 → FULL
                              │   没有需求则维持 RX_ONLY
                              └─ 上层预检查 + PREPARE
                                 READY → COMMIT（真实边界复查）
                                  ├─ ACTIVITY / PREP_PENDING：未提交，可撤销
                                  ├─ COMMITTED_PENDING：STOPPING → POLL
                                  └─ STOP_CONFIRMED：解除回调 → 不可查 → STOPPED
未知/失败/已启动事务超过预算 → FAULT_UNKNOWN/CLOSED
~~~

- `can_sm_finalize` 是唯一推进停机 PREPARE/COMMIT/POLL 的前台位置，先重新获取当前 request/allowed、RX pending/loss、TX 软件 pending、status_known 等 guard；真实板级 COMMIT 必须在实际生产者/中断和 wake 边界重新检查，guard 只是先验快照。
- PREP_PENDING/READY 表示已经开始可撤销准备，需跟踪 quiesce_started；ACTIVITY 不开始新的准备，但若已有准备就需走 ABORT。UNSUPPORTED 只有无准备副作用时合法，可保留 STOP_PENDING 和有效旧期，不循环尝试。ABORT_PENDING 表示同一恢复未完成，不得重开。
- 提交后设备状态可能因停机合法变得不可查；CanSM 消费旧 sticky 但不让旧样本挟持或终止板级唯一 POLL。STOP_CONFIRMED 后才解除回调、撤销 observable、消费残留 sticky；POLL 失败或超出事务预算进入未知故障。真实 A2 仍必须证明停机后 status 访问涉及的时钟/寄存器安全，不能仅用 Host 证明。
- stop_budget 从首次尝试准备起算，使用无符号时差；新 tick 才推进等待中的事务，同一 tick 不重复发出相同动作。PREPARE READY 后允许在同一次调用实际 COMMIT；可复核取消的活动立即处理。尚在等待可知 backlog 等前置条件时不宣称停止完成。

## 4. 三个固定板级角色，不引入通用设备层

| 角色 | EVB 真实 A1 | Host fake（独立测试角色） |
|---|---|---|
| `can_sm_port_prepare(cfg, CHECK/START)` | CHECK 在编译存在的 CAN0..CAN3 实例中核对 channel→实际 bus；START 返回 UNPROVEN，不访问硬件。 | CHECK 核对 fake bus；START 消费一份独立 cold 资格，确认停止后需单独 OLD_ISOLATED。 |
| `can_sm_port_enable(cfg)` | 无已批准 prepare 资格，返回 FAILED。 | 合法准备后提供 enable 结果，可注入失败和短代际变化。 |
| `can_sm_port_quiesce(cfg, action, guard)` | PREPARE 返回无副作用 UNSUPPORTED；其余 UNKNOWN，不能凭空报告 RESTORED/STOP_CONFIRMED。 | 可注入 PREPARE/COMMIT 执行时的 RX、wake，以及各阶段确认/失败/迟到等。 |

CanSM 源文件不包含 board_cfg.h，也不直接依赖 EVB 函数；真实角色在 `src/boards/cvm0146_evb/board_cfg.c`，Host 在 `project/evb_body_demo/tests/test_managed.c`。真实 EVB A1 编译预设即使选中，也不能据此认为受管硬件已启用。下一步应先查原厂公开接口、安全 status/clock 时序和实际隔离证据，不为实现本阶段而改 SDK/reg，也不在此新增 TJA 初始化路径去尝试不具备证据的硬件启动。

## 5. Demo 同一轮 RX/APP/TX 交接

实际 `body_demo_run`（managed 分支）：

~~~text
app_signal_tick → comm_rx_run
  positive elapsed: canif_status_run
  each port: CanSM prepare → managed_sync（先禁用业务 RX/TX 并失效）
  dbc_bind_rx_elapsed → observe_permit → canif_rx_run
       ↓
positive elapsed: board_io_sample → body_app_step
       ↓
comm_finalize → CanSM finalize → managed_sync → off_groups
       ↓
若 off_groups 非零：body_app_finalize_remote（同一模块私有 state）
       ↓
board_io_apply(final state)
positive elapsed: body_events_publish（只尝试一次）
demo_publish(final state) → comm_tx_run → dbc_bind_tx_elapsed → canif_tx_run
~~~

业务条件为 ComM requested && allowed，并且实际 owner valid 与 CanIf FULL。禁用 DBC RX 使对应 RTE 组失效，禁用 TX 阻止新的主动事件/周期/重试；CanIf 负责已经接受但未提交的软件队列处置。CAN0 关闭只影响 Lamp 组；CAN1 关闭还令 permit_gap 并影响 Lamp/RGB 两组。RX_ONLY 仍允许 CanIf 物理接收及路由，但 A1 没有 DBC 监控例外，产品收到的 RX 不能继续刷新关闭的业务。业务重新打开前 arm route fence，再开 DBC RX/TX，必须重新收到数据。该 fence 仅证明软件 ISR 入队边界，不证明旧 HW 邮箱已隔离。短物理断档由 owner epoch 处理，业务许可与 200/300 ms 数据年龄是独立机制。

APP 正常 step 后如果最后一次需求/许可复查发生变化，`body_app_finalize_remote(off_groups)` 对同一私有 state 执行安全收尾：CAN1 权威断档重置许可及等待新命令状态，受影响远程组置 OFF/SAFE_OFF 并停闪烁相位；质量/标签/代际仍如实反映 RTE（包括健康 CAN0 的 fresh 但 policy-invalid 命令），不因抑制执行伪造数据无效。LOCAL 保留本地目标与所选模式。不重扫按键、不重跑业务决策、healthy 组的相位不受影响。实际输出与 demo_publish 共享最后状态而非两个临时副本。

零 elapsed 仍消费既有异常，处理 RX/permission、finalize；有远程失效时也可执行安全收尾与输出更新；不重新调用有时基的采样/按键事件发布，硬件周期状态采样同样仅正 elapsed，首次/复开/TX 的资格复查独立。TX 中发现的 sticky 在下一轮前半被同步，不允许因那时硬件已 ACTIVE 而延续旧期。

### 5.1 完整直通示例（Host）

冷态两路均无请求/无许可、未访问控制器。测试通过真实请求入口开放两路许可和 APP 请求，fake 分别提交冷启动依据；CanSM 建新期，DBC 开门。S4 切 REMOTE，CAN1 收到 0x220 ALLOW（300 ms），随后 CAN0 0x120 LampCommand（200 ms），真实解析和 RTE 交接、APP 输出及状态帧发布。POWER 接替持有 CAN0，APP 释放不停止业务；最后 POWER 释放，同轮 CAN0 停止接收业务与发送，Lamp SAFE_OFF、CAN1 继续。若假板能够完成真实边界合同，CAN0 停止已确认后重新申请，必须提供 OLD_ISOLATED 和新 epoch、新收到的 LampCommand；若假板返回 UNSUPPORTED 且未准备，则可按原 epoch 有条件复开，但需业务新命令。真实 EVB 当前不具备正向首次启动/物理停止证据，此完整过程仅是 Host 模型验证场景。

## 6. 文件边界与后续

| 范围 | 文件 |
|---|---|
| 模块公共 API 与实现 | `src/include/ulp/{can_sm,com_m}.h`、`src/mid/{can_sm,com_m}/{Makefile,*.c}` |
| A0 协作入口 | `canif.c/h` 的受管数量和配置核对，现有 CanBuf/DBC 线值格式不改。 |
| 真实板级角色 | `src/boards/cvm0146_evb/board_cfg.c` |
| Demo 产品 | `project/evb_body_demo/{main.c,comm.c,comm.h,body_app.c,body_app.h}` |
| 编译与测试 | `src/Makefile`、`configs/evb_body_demo_managed.config`、`project/evb_body_demo/tests/test_managed.c`、`run_host.py` |

专项验收证据独立归入 07-评审与验证/通信验收，本文不预写实测通过。A2 要证明真正启动、旧邮箱与回调责任隔离、实际恢复及安全状态读取。B 阶段才实现 CanNm 的网络状态/消息与受管门协作；后续诊断与低功耗还需分别定义各自事实和真实唤醒，不把 A1 直通临时 fake 或产品的 100 ms 预算用作实板安全承诺。
