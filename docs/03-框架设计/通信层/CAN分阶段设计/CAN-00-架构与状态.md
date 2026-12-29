# CAN-00 通信架构、职责与状态

[阶段索引](README.md) · 本篇描述当前边界和拟议协作。系统目标见[通信与网络管理](../../../02-系统设计/UFM通信与网络管理系统设计.md)。

## 正常通路

普通 EVB 和 TurnLamp 由板级启动，再调用 `canif_init`。Body Demo 按预设选择普通或受管路径。受管路径先静态绑定，专用冷启动探针才自动发 APP 请求。CanNm 尚未接入。固定在线产品可以继续只用 Driver、收发器和 CanIf。

```text
RX   控制器 → Driver ISR → CanBuf RX → CanIf 前台 → ISO-TP / DBC / 未来 NM
TX   协议 → CanIf → CanBuf TX → Driver → 邮箱 → 总线
控制  产品 comm.c 读取 ComM 请求 → CanSM prepare → RX / 业务 → finalize → TX
```

## CAN-00.1 数据由谁写

| 模块 | 写入与接口 | 边界 |
|---|---|---|
| [Driver](../../../../src/drivers/can/can0_cvm0146.c) | init/send/recv/filt/status，寄存器、邮箱、错误锁存及断链代次 | 回调注册期间 ISR 拥有 RX，轮询和重配过滤拒绝并用 |
| [CanTrcv](../../../../src/include/ulp/can_trcv.h) | cfg/set/get，型号实现操作引脚，公共层更新请求模式 | get 只返回最后成功请求。引脚回读不能证明器件休眠 |
| [CanIf](../../../../src/mid/canif/canif.c) | ISR 写 RX 生产位置和到达时间，前台消费、写 TX 队列、发布 gate | observe 只读，take_fault 由 CanSM 消费。建议将 Shell 的 observer 写入改为专用入口 |
| [CanSM](../../../../src/mid/can_sm/can_sm.c) | prepare/finalize/get，分配 epoch，管理通道阶段、超时和停机事务 | 板级返回物理证据。CanIf 允许在下次调度前撤销准入 |
| [ComM](../../../../src/mid/com_m/com_m.c) | request/allow/get，前台写 APP、POWER 请求位与许可 | DIAG 待接入。集中与 CanSM 重复的通道校验前须保留重号、漏配、错绑反例 |
| CanNm（设计） | 网络请求、NM 收发、计时、网络保持 | 由产品调度传递状态，不直接操作控制器或决定整机休眠 |

## CAN-00.2 三个场景

1. 控制器 ERROR_ACTIVE 仍可处于 RX_ONLY。[Body Demo](../../../../project/evb_body_demo/comm.c) 的 comm_port_state 报控制器观测，business_open 还要求请求、许可、有效 epoch 和 FULL。发布在线信号前先确定信号定义，旧命令失效后等待新的合法输入。
2. 最后一个用户释放时，拟将本地请求撤给 NM。远端活动可以保持通道，不能回写为本地请求。网络可睡后才准备停机。提交前收到活动可撤销，须等硬件恢复原状态。提交后保留新请求，先确认停机再开新 epoch。当前 finalize 的唤醒输入固定为 false，真实唤醒待接入。
3. 短断链前后即使状态相同，Driver 代次也可能变化。CanIf 阻止旧请求继续提交，CanSM 管理生命周期。发送 token 只关联单次请求。[EVB 诊断](../../../../src/tasks/cvm0146_evb/comm.c) 的 diag_offline 只看 bus_off/status_error，需复现仅代次变化时旧 ISO-TP 是否继续。

## 验证缺口

[现有用例](../../../../project/evb_body_demo/tests/test_managed.c)覆盖单口代次、撤销及提交后状态。test_stop_overflow 只验证当轮禁止停机。rx_loss 若在 stop_timer 启动前锁存，可能长时间阻止准备。下一步验证排空、重新采样、再次丢失和唤醒竞争，未建立重新准入依据前不能直接清位。
