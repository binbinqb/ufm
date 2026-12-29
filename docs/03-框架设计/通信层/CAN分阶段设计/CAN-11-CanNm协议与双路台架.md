# CAN-11 CanNm 协议与双路台架

本阶段交付两节点经典 CAN NM 核心和隔离的 Body Demo 台架配置。默认产品、受管配置和 CAN1 均未启用 NM。板上保留探针，复位后 CAN0 会主动发送 0x510。接入其他网络前应换回相应产品固件。

## 设计依据与取舍

对照 [AUTOSAR CP R24-11 CanNm 第 7.2 节](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANNetworkManagement.pdf#page=22)、openAUTOSAR classic-platform 的 communication/CanNm/src/CanNm.c（ReadySleep_to_NormalOperation 和 ReadySleep_to_RepeatMessage）以及 autoas/as 的 infras/communication/CanNm/CanNm.c（434～483、803～825 行）。按 CAN-06 的轻量规则区分普通接收、本地请求和明确重复请求。当前没有真实 TX 确认链，不能照搬发送确认续期，也不声明 AUTOSAR 一致性。

| 当前状态 | 事件及动作 |
|---|---|
| OFFLINE | 链路不可用，清除待处理事件。上线或换代后从 BUS_SLEEP 开始 |
| BUS_SLEEP | 本地请求或已验证对端帧触发 REPEAT_MESSAGE，立即计划一帧 |
| REPEAT_MESSAGE | 窗口到期，有本地需求转 NORMAL_OPERATION，否则转 READY_SLEEP |
| NORMAL_OPERATION | 周期发送，释放转 READY_SLEEP，重复请求重进重复窗口 |
| READY_SLEEP | 普通帧只按入队时间续期，本地请求转 NORMAL，重复请求转 REPEAT，静默到期转 PREPARE |
| PREPARE_BUS_SLEEP | 新活动优先重入 REPEAT，否则准备期结束转 BUS_SLEEP |

产品静态持有 can_nm_t。前台先用 can_nm_link 同步可用性及代次，再由 CanIf 精确路由调用 can_nm_receive，最后每轮执行一次 can_nm_run。帧只在回调内读取，不保留指针。队列忙时记入 enqueue_failed，下个周期再尝试。停止计划不能撤回已经交给 CanIf 或硬件的帧。can_nm_hold 仅供后续通道保持仲裁，不能写回 ComM 用户需求。

## 台架矩阵及复现

CAN0 标准数据帧，DLC 8。本机发送 0x510，首字节 0x10。对端发送 0x511，首字节 0x11。第二字节仅允许 0 或 1，位 0 表示重复请求。发送其余字节清零。首次上线本地请求 800 ms，周期 100 ms，重复窗口 400 ms，静默 1000 ms，准备 300 ms。以上仅为测试参数。

1. 主机执行 python -B -m unittest scripts.tests.test_can_nm scripts.tests.test_build。前者覆盖两种枚举宽度、时间回绕、延迟分发、窗口边界、断链与换代，后者 20 项构建测试通过。工具 test_hardware_export.py 另有 7 项通过，默认 Body Demo 生成一致性检查通过。
2. 在 outputs 下准备独立工程副本。仓库根目录执行 python -B project/evb_body_demo/tests/nm_probe.py outputs/副本名/work。脚本复用硬件规划器与模板，在副本生成 CAN Driver 和 CanIf 四个文件，包含 ID 冲突、邮箱预算检查和独立 NM 回调。该脚本只用于隔离构建，普通产品生成会覆盖探针矩阵。
3. 仅在副本的 evb_body_demo.config 增加 CONFIG_EVB_BODY_DEMO_NM_PROBE=y，保持 CAN_MANAGED 关闭，按构建说明生成并刷新 Keil 工程。AC6 全量编译 0 错误、0 警告。正式产品矩阵未定，GUI 未提供 NM 编辑。
4. 隔离 EVB 接 Kvaser 两路 500 kbit/s，启动请求及休眠窗口结束后执行 project/evb_body_demo/tests/nm_peer.py 中的 check_peer。调用方提供双路总线、带阶段标记的采集函数和帧列表。仅限无功率负载台架。

## 一次烧录结果

原镜像双备份一致，烧录一次，1 MiB PFlash 回读与预期逐字节相同。新镜像 SHA-256 为 0ac50733cd2238ff031bf804702c4e3a1ccdec68cc9d8a4e00bdefcb0a819d65。证据位于本机 outputs/can11-nm-uki775gm 的 board.log、traffic.json、load.log 和 after.bin。

| 输入 | 实际观察 |
|---|---|
| DLC 7、本机节点号 | 均未触发 NM，最终拒收计数 2 |
| 首次有效对端 NM | 回发 4 帧，间隔 100.00、100.09、100.10 ms |
| READY 中两次普通 NM，间隔约 900 ms | 两个观察窗均无回发，第二次已跨越原静默截止时间 |
| 重复请求 | 回发 4 帧，间隔 99.74、100.09、100.15 ms |
| 后续静默 | 未新增 NM，最终状态值 1 即 BUS_SLEEP，入队失败 0 |
| 双路业务回归 | 共采集 407 帧，0 错误帧，CAN1 无 0x510，双路 READY，OFF/DENY 和超时检查通过 |

采集跳过上电最初的主动请求，不能据此确认启动帧数。测试使用模拟对端，未测试真实双 ECU 同时释放、队列拥塞、Bus-Off 或物理唤醒。BUS_SLEEP 仅表示 NM 协议可睡，DBC 仍运行。后续需接入 ComM 获准请求、CanSM 通道保持与真实停机确认，再验证整机休眠。
