# CAN-08.3 / 08.4　RX 覆盖观测与初始化表压缩

[阶段索引](README.md) · 四路独立驱动已同步修改，普通 Body Demo 一份镜像、一次烧录验证 CAN0/1。沿用 [08.2](CAN-08.2-初始化结果与双路实板验收.md) 的隔离配置和接线。板上保留本版。

## 1　怎样读覆盖事件

通过 canN.status 读取 events。只有返回成功时才使用快照。读状态不清历史，CAN_IOCTL_CLEAR_ERR 或重新初始化会清除驱动锁存。先记录再清除。

| 来源 | 观察入口 | 含义 |
|---|---|---|
| RX 邮箱 CODE 6 | 新增 CAN_ERR_RX_OVERRUN，0x0800 | 至少一次在取帧前观测到覆盖。多次观测合并，无法据此计算丢帧数量 |
| ESR1.ERROVR | 原 CAN_ERR_OVERFLOW，0x0400 | 控制器错误状态覆盖 |
| CanIf RX 队列满 | CanIf 入队失败统计 | 软件交接丢弃 |

轮询和中断共用 can_recv。保留原 CS 快照、忙检查、清标志和 SDK 取帧顺序。取完帧后依据快照判定 CODE 6，只在命中时保存 PRIMASK、关中断、合并事件位并恢复原屏蔽状态。继续上交最新帧，不新增寄存器读取或错误回调。受管 CanIf 现有 hardware_loss 仍按 ERROVR 判断，本批不改变停机或降级策略。

## 2　压缩了什么

每口保留两个静态描述。第一个配置 RX MB0，第二个从 rx_count 开始连续配置 tx_count 个 TX 邮箱。默认仍为 MB16～31。MB1～15 继续留给接收过滤。只有连续且属性相同的邮箱可以合并。后续若专用 TX 邮箱属性不同，需按属性拆段。

同基线、同工具链、同一普通 Body Demo 预设，单位为字节。

| 指标 | 08.2 | 本版 | 变化 |
|---|---:|---:|---:|
| 每口 mailboxes 静态表 | 340 | 40 | −300 |
| 整机 ZI | 10536 | 9936 | −600 |
| 整机 RW 初始化数据 | 1088 | 1088 | 0 |
| 整机静态 RAM（RW + ZI） | 11624 | 11024 | −600 |
| Code | 123532 | 123484 | −48 |
| RO 数据 | 3396 | 3396 | 0 |

表占用已包含在 ZI 中。CAN0 反汇编中 can_init 的 SUB SP 由 216 降至 208，can_recv 由 112 增至 128，函数入口 PUSH 均为 8 字节。接收路径局部预留增加 16 字节，不能将静态节省当作栈余量。尚未测中断嵌套水位或满载时延。四路产品的 1200 字节收益仍是推算。

## 3　验证记录

- 四路主机测试覆盖 CODE 7 忙、CODE 2 正常、CODE 6 轮询与回调、ACK 位共存、重复查询、清除和重初始化。初始化测试单独断言两项描述及长度 1、16，再按原有 17 槽固定序列验证属性和顺序。
- Keil AC6 隔离全量构建 0 错误、0 警告。两次 1 MiB PFlash 备份均与 08.2 烧录结果一致。一次写入 Bank 0 前 129024 字节，HEX 数据 127004 字节，其余 2020 字节保留原值。全片读回逐字节匹配。未操作 DFlash 或 EEE。
- Kvaser CH1 对 CAN0、CH2 对 CAN1，500 kbit/s。排空历史后观察 1.6 秒，再以约 50 ms 周期发送 0x120 和 0x221 关闭命令 0.75 秒，停发观察 1.2 秒。未发送远端授权。三段共采到 184 帧，未观察到错误帧、扩展帧或通道外 ID。
- 两路 CommandQuality 均由 NEVER 到 FRESH 再到 STALE，CAN0 标签回显 0x58。运行约 8 秒时两路 err_events 均读到 0x0000。此工况未触发真实覆盖。未做 Bus-Off 注入、物理满载或 CAN2/3 外部接线验证。测试结束释放 Kvaser，后续收发需在线 ACK 节点。

| 通道 | ID | 初始窗口帧数 | 周期中位数 |
|---|---|---:|---:|
| CAN0 | 0x180 | 32 | 50.12 ms |
| CAN0 | 0x182 | 16 | 100.14 ms |
| CAN1 | 0x280 | 16 | 100.14 ms |
| CAN1 | 0x281 | 16 | 100.14 ms |
| CAN1 | 0x282 | 3 | 500.60 ms |

## 附录　复核入口

[CAN0 实现](../../../../src/drivers/can/can0_cvm0146.c)、[状态定义](../../../../src/include/ulp/can.h)、[启动与覆盖测试](../../../../scripts/tests/can_cvm0146_startup.c)、[逐槽测试](../../../../tools/can_dbc_tools/tests/can_config.c)。原厂 [FlexCanDrv_Configure 与 CfgMsgObj](../../../../src/cpu/cvm0146/sdk/drivers/flexcan/flexcan_drv.c) 按实际槽号展开配置，未改 SDK。

~~~powershell
python -B -m unittest scripts.tests.test_can_cvm0146_startup.TestCanStartup.test_driver_and_shell -v
Set-Location tools/can_dbc_tools/tests
python -B -m unittest test_canif.CanIfTest.test_driver_mailbox_selection -v
~~~

为隔离并行存储改动，两版均在 99143c3 基础上覆盖对应 CAN 文件构建。本机对照目录 outputs/can082-nm7j8sqy 和 outputs/can0834-khfmi3if。本版 build.log、load.log、traffic.json 与读回保存在后者。仅本次镜像的 MAP 和 DWARF 确认 dev 地址 0x1FFF0870、0x1FFF0894，err_events 偏移 0x1C。重新链接后不可直接复用地址。

整片 PFlash SHA-256 为 `2becdff9ff4ec5c32bee6a2160eaa997f5472d36e91f17fd5362da340405cd18`。
