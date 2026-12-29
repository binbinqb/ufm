# CAN-12 受管网络停机与本地重开

**适用范围**　隔离 CVM0146 EVB Body Demo，CAN0 参加两节点 NM，CAN1 保持业务通信。默认产品关闭。本地请求可以恢复被冻结的控制器，未实现总线远程唤醒、整机低功耗或自动 Bus-Off 恢复。探针重启后会主动发报，9 秒后持续发报，不能直接接车。

## 1. 六个模块如何配合

| 模块 | 持有的数据与动作 | 实现位置 |
|---|---|---|
| ComM | 持有分用户请求和产品许可。最后一位用户释放时关闭业务权限 | src/mid/com_m/com_m.c |
| CanNm | 持有协议状态、周期与静默窗口。保持需求只交给 CanSM，不写回用户位 | src/mid/can_nm/can_nm.c |
| CanSM | 仲裁启停、维护轮次与故障。只有硬件确认以及 CanIf 解除回调后才发布 STOPPED | src/mid/can_sm/can_sm.c |
| CanIf | 维护通道门、队列和接收边界。仅协议期间清除旧软件发送队列，只允许指定标准数据帧 ID 申请发送 | src/mid/canif/canif.c |
| CanTrcv | 请求 TJA1042 待机或正常，检查 STB 引脚，失配使缓存失效 | src/drivers/can_trcv/can_trcv_tja1042.c |
| CAN Driver | CAN0、CAN1 各自实现冻结、只读复核及有界退出，检查 RX 标志和 TX 邮箱状态 | src/drivers/can/can0_cvm0146.c 和 can1_cvm0146.c |

产品前台 project/evb_body_demo/comm.c 在接收前合并当前请求与上轮 NM 保持。CanIf 分发后，先按最新许可和轮次处理 NM，再把本地请求与协议保持交给 CanSM。许可撤销优先。提交发送前重新检查轮次和门。DBC 只在 com_m_get_access 返回 FULL 时开放。受管 NM 使用通道入口边界，独立于 DBC 重新开放时使用的接收边界。软件关门无法召回已交给硬件的帧。

## 2. 板级事务

1. 首次启动使用独立的 BENCH_ISOLATED 结果。STB 高电平确认后配置控制器和滤波器，冻结核对邮箱，再退出冻结、绑定回调、请求正常、检查状态并开放本轮。原 A2 冷启动探针仍要求 POR，两个探针互斥。
2. 协议可睡后切 RX_ONLY。PREPARE 不改变硬件。COMMIT 冻结控制器后复核硬件邮箱、软件队列、错误及代次。此台架没有异步唤醒输入，只有前台本地请求。
3. 发现待处理活动时先退出冻结再撤销本次停机。不确定时尝试待机并报告故障。确认空闲后请求 STB 高，再次检查冻结和邮箱，CanSM 关门并解除回调。
4. 本地重新请求时复查原控制器冻结、邮箱及 STB，保留滤波器退出冻结。成功重挂回调及确认 NORMAL 后开放新轮次。未获旧轮次隔离证据时禁止重开。

冻结用于停止收发。STB 引脚读回不能证明芯片内部状态或待机电流。当前只验证 CAN0 的真实停机重开，CAN1 作为连续通信对照。CAN2/3 没有扩展这些台架命令。

## 3. 对照来源

- [AUTOSAR ComM](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_COMManager.pdf) 和 [CanNm](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANNetworkManagement.pdf)。AutoAS 的 infras/communication/ComM/ComM.c 分开调用 Nm_NetworkRelease 和总线模式查询，CanNm/CanNm.c 区分普通续期与重复请求。
- [CanSM](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANStateManager.pdf) 和 [CanIf](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANInterface.pdf)。openAUTOSAR classic-platform 的 communication/CanSM/src/CanSM.c 单独调用 CanIf_SetPduMode。AutoAS 的 CanSM/CanSM.c 分别请求 STOPPED、SLEEP 和 STARTED。UFM 分开管理业务权限、协议发送和硬件冻结。
- [CAN Driver](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANDriver.pdf) 和 [CanTrcv](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANTransceiverDriver.pdf)。使用 CVM0146 SDK 的 FRZACK、NOTRDY 和 TJA1042 引脚验证本平台操作，未引入完整 AUTOSAR 模式通知体系。

## 4. 复现与结果

主机执行 python -B project/evb_body_demo/tests/run_host.py --lifecycle。两种枚举宽度各验证正常停机重开、许可撤销、代次变化、缺少重开证据，共 8 次通过。--managed 42 次、--cold-probe 30 次通过。scripts.tests.test_build、test_evb_managed_board、test_can_nm 合计 22 项通过。

沿用 [CAN-11 隔离生成步骤](CAN-11-CanNm协议与双路台架.md)，本次在副本选择 evb_body_demo_managed.config，保留 CONFIG_CAN_MANAGED=y 并增加 CONFIG_EVB_BODY_DEMO_NM_PROBE=y。由 nm_probe.py 生成四个隔离配置文件。AC6 全量构建 0 错误、0 警告。备份两次比对一致后烧录一次，1 MiB PFlash 回读逐字节一致。保留镜像 SHA-256 为 29199277f2b9968d1d52dcc92a655f877f353b0d8badb280d95f7439d09d911a。

| 时间及刺激 | 实板观察 |
|---|---|
| 启动，两路 500 kbit/s | CAN0 发送业务及 NM，CAN1 发送业务 |
| 4 秒释放 CAN0，约 4.25 秒注入 0x511，数据 11 01 00 00 00 00 00 00 | 650 ms 内 CAN0 仅发送 4 帧 0x510，首字节 0x10 |
| 约 7.5 秒采样 | CAN0 MCR 0x59A30060，FRZACK 与 NOTRDY 均为 1，CanSM STOPPED，轮次 1。1.65 秒观察窗 CAN0 无帧 |
| 9 秒本地重新请求，约 12.5 秒采样 | CAN0 MCR 0x00A30060，两位均清零，AVAILABLE，轮次 2。恢复业务及 NM，双路 OFF 输入与停发超时检查通过 |
| CAN1 对照 | 两次均为 AVAILABLE，轮次 1，MCR 0x00A30040。0x280 共 122 帧，相邻最大间隔 100.31 ms |

总计 560 帧，0 错误帧。两次采样的驱动错误事件均为零。本机证据位于 outputs/can12-vnhln8dq 的 final.log、board.py、traffic.json、board.log、load.log。地址仅适用于本次链接。未实测冻结瞬间并发到帧、硬件故障注入、长期反复启停或物理唤醒。
