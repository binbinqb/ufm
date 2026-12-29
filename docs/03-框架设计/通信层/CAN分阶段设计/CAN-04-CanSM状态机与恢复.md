# CAN-04　CanSM 状态机与 Bus-Off 恢复评审

**当前结论**　受管通道支持有条件冷启动、撤销停机和故障隔离。EVB 板级实现尚未支持正常物理停机，也没有 Bus-Off 后自动重启路径。保留现有故障关门策略。建议先补故障记录和停机阻塞观测，再验证硬件隔离，最后评审是否启用自动恢复。

## 04.1　一次前台循环谁负责什么

以 evb_body_demo 的受管配置为例。普通通道不套用此状态机。

| 顺序 | 调用与数据归属 |
|---|---|
| 接收与采样 | 驱动提供控制器状态和 Bus-Off 代次。CanIf 管回调、队列、实际门控和粘滞故障，发现异常可立即收紧许可 |
| 业务前 | managed_prepare 取 ComM 的 requested 和 allowed。CanSM 消费故障、处理启动或撤销停机。managed_sync 根据有效轮次和 FULL 同步业务 |
| 业务后 | comm_finalize 重新取需求，CanSM 再检查故障和停机条件，随后再次同步业务。这样本轮刚撤销的许可可在输出和发布前生效 |
| 板级操作 | CanSM 选择动作，板级代码操作控制器和 CanTrcv，返回能证明的结果。CanNm 不直接开门，后续唤醒需求通过产品接入 |

保留 prepare 和 finalize 两次检查。两者返回 0 仍可能发生启动失败或停机超时。业务应读取实际视图，调试时同时看 phase、reason、epoch_valid、gate。当前产品传入的 wake_pending 固定为 false，不能据此认定真实唤醒已接入。

## 04.2　按状态看启动和停机

有效需求要求 requested 和 allowed 同时成立。epoch 是本口通信轮次，bus_off_generation 是驱动记录的断链代次，二者不能互相替代。

| 当前阶段 | 触发与动作 | 去向 |
|---|---|---|
| NOT_READY | 有效需求到达，板级 START 须给出 COLD_PROVEN | 进入 STARTING，证据不足则 FAULT_UNKNOWN |
| STARTING | 允许采样、挂接接收、读取代次、板级使能、按原代次申请新轮次 | 成功才更新 epoch 并进入 AVAILABLE |
| AVAILABLE | 需求撤销或许可收回，CanIf 切 RX_ONLY，清软件待发 | STOP_PENDING |
| STOP_PENDING | 尚未动硬件时恢复需求可申请 FULL。已启动准备则先 ABORT，等 RESTORED 后再复核 | 成功保留原 epoch。恢复失败进入 FAULT_UNKNOWN |
| STOP_PENDING | 无阻塞才 PREPARE。READY 后同轮 COMMIT，发现活动则撤销。首次 UNSUPPORTED 停在 RX_ONLY | 已提交进入 STOPPING，立即确认可直接完成 |
| STOPPING | 只等板级 POLL 确认，新的请求不能复用旧轮次。确认后解除挂接、关闭采样、清旧故障 | 成功 STOPPED，超时或结果不明进入 FAULT_UNKNOWN |
| STOPPED | 再次有需求，START 必须证明 OLD_ISOLATED | 成功开放新 epoch |
| FAULT_UNKNOWN | 本口轮次失效，尝试关门。重新请求或状态变好均不会触发 start_port | 保持隔离，当前没有自动退出分支 |

**提交边界**　PREPARE 仍可撤销，COMMIT 已提交或结果不明时不能再发第二次 CONTAIN。STOPPING 期间控制器可能已不可读，旧故障位不能替代板级确认。启动交接后若失败且软件关门成功，CanSM 才有一次板级收敛机会。STB 读高也不能证明邮箱已清空。

EVB 冷启动探针使能时检查收发器 NORMAL、STB 低及控制器 ERROR_ACTIVE。板级停机 PREPARE 当前返回 UNSUPPORTED。此时恢复需求可能重开原轮次，不能将它计作一次物理停机再启动。

## 04.3　为什么可能一直停在 RX_ONLY

产品 CAN0、CAN1 的 stop_budget_ms 均为 100 ms。计时从首次允许执行 PREPARE 开始。首次准备前若有有效需求、唤醒、RX 积压、接收损失、状态未知或软件待发，阻塞检查先返回。已开始计时后按无符号时间差达到预算判超时，首次 UNSUPPORTED 会撤掉计时。

**可复核的反例**　同一轮次内 RX 队列溢出，随后队列已排空，用户释放需求。CanIf 的 queue_loss 仍置位，stop_blocked 阻止首次 PREPARE，预算尚未启动。即使经过 101 ms 也不会仅凭时间进入超时。再次申请 FULL 沿用原轮次，不能清掉这条历史记录。硬件事件 CAN_ERR_OVERFLOW 也会置位另一条损失记录，具体含义见 [CAN-03](CAN-03-CanIf与CanBuf.md)。

已有 stop-overflow 只检查硬件事件后第一步。建议补测软件溢出、跨预算等待和再次请求后释放。先分别显示阻塞原因、持续时间和损失来源。若产品允许解除阻塞，须定义谁能确认丢失期间没有遗漏唤醒，以及如何防止确认时抹掉新事件。暂不自动清位或强制关机。

## 04.4　断链后如何决定能否恢复

当前 sample_managed 遇到状态读取失败、Bus-Off 或代次变化时锁存原因并关闭通道。CanSM 的 observe 在正常运行阶段取走位图后统一记为 STATUS。因此控制器已经回到正常状态也可能保持关门，单看 reason 无法区分三类原因。

建议先在 CanSM 每口保留首次故障位图、采样时间、原 epoch 和观测代次，后续重复采样不覆盖首次原因。CanIf 继续负责采样，其他模块只读快照。一次 Bus-Off 同时带有代次变化只计一次。仅发现代次跳变时保留差值，不能推断每次故障的发生时间。

下表为待评审方案，尚未实现。沿用[旧邮箱隔离条件](CAN-01.4-BusOff与旧邮箱隔离.md)。

| 步骤 | 放行条件 | 不满足时 |
|---|---|---|
| 分类 | 能确认断链，且板级支持隔离与重启 | 状态未知、提交结果不明或无隔离证据时保持关闭 |
| 等待 | 按本口连续故障次数选择短等待 L1 或长等待 L2，等待结束后重读需求和许可 | 无需求不重启，达到产品上限后锁定 |
| 隔离与重启 | 板级证明旧邮箱、接收生产者和旧回调责任已处理。复核收发器和控制器，挂接期间代次未变 | 任一步失败均不恢复旧轮次，不重放旧软件队列 |
| 开放与观察 | 新轮次建立后重新同步业务。按产品要求观察稳定窗口与真实发送结果 | 再次断链继续升级。没有发送完成证据时不得把 submitted 当作成功 |

L1、L2、升级阈值、重试上限和稳定判据均待产品确定。100 ms 停机预算不得复用。若要求先验证发送再开放业务，现有 open_epoch 直接发布 FULL，需另行设计受限探测路径并验证，不能依赖当前 RX_ONLY 发探测帧。

## 04.5　实施与验收顺序

1. **先补主机反例**。分别注入状态读取失败、同次 Bus-Off 与代次变化、仅代次变化。验证首因可追溯、CAN1 不受 CAN0 影响、请求持续存在也不绕过隔离。
2. **验证停机边界**。首次 PREPARE 后测试预算前一毫秒、正好到期、计时回绕。分别在 COMMIT 前后插入请求、RX 和唤醒。前者验证撤销恢复，后者验证只轮询原事务。
3. **再验板级能力**。在独立试验配置核对收发器引脚、邮箱、回调和总线记录。确认旧帧不会在重启后上总线，再评审恢复开关。未完成前保留故障关闭。
4. **衔接 CAN-05**。检查多用户释放、许可变化、唤醒锁存和故障期间持续请求。ComM 不持有第二套 CanSM 故障计数或硬件状态。

## 附录　走读与测试依据

基点 a0988e1。[CanSM](../../../../src/mid/can_sm/can_sm.c) 的 observe、start_port、advance_stop、committed 和 fail_port，[CanIf](../../../../src/mid/canif/canif.c) 的 sample_managed 和 canif_managed_open_epoch，[EVB 板级实现](../../../../src/boards/cvm0146_evb/board_cfg.c)及[产品调用](../../../../project/evb_body_demo/comm.c)。

| 本地参考源码 | 取舍 |
|---|---|
| XMen，BSWCode/CanSM/src/CanSM.c，3872～3913 行 | 按 BorCounterL1ToL2 选择 BorTimeL1 或 BorTimeL2，另有 BorTimeTxEnsured。借鉴分级与稳定观察分开计时，不移植参数 |
| HaloOS，vcos_components_communication/net_manager/cansm/src/cansm.c，185～212、483～522 行 | 回调置 bus_off_event，状态机处理事件并更新计数。UFM 保留 CanIf 锁存与 CanSM 前台消费，建议升级计数饱和，避免回绕降级 |

在仓库根目录分别运行以下命令，使用脚本临时目录。

```powershell
python -B project/evb_body_demo/tests/run_host.py --managed
python -B project/evb_body_demo/tests/run_host.py --cold-probe
```

[受管测试](../../../../project/evb_body_demo/tests/test_managed.c) 21 个场景，[冷启动测试](../../../../project/evb_body_demo/tests/test_cold_probe.c) 15 个场景，均通过 native 和 short-enum 两种构建，共 72 次主机执行。板级动作由测试替身提供。本轮未新增用例、未做目标编译、实车或台架故障注入，未验收自动恢复。
