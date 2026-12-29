# CAN-08.1　四路默认邮箱配置主机基线

> 后续更新见 [CAN-08.3 / 08.4](CAN-08.3-08.4-覆盖观测与邮箱压缩.md)。下文的 17 项描述为压缩前基线，现版已用两项描述，仍配置 17 个邮箱。

[阶段索引](README.md) · 本批只增强主机测试。四个驱动仍各用 17 项描述，尚未压缩，也没有新增可用 RAM。

## 1　以后改驱动时看哪两项

[测试入口](../../../../tools/can_dbc_tools/tests/test_canif.py) 逐路提取 can0_cvm0146.c 到 can3_cvm0146.c 的初始化、过滤和发送选槽代码。[配置替身](../../../../tools/can_dbc_tools/tests/can_config.c) 在驱动调用 FlexCanDrv_Configure 时分两层检查。

1. **当前表示**。正常初始化必须调用配置入口一次，当前 msgNum 必须为 17。压缩时单独调整数量断言，避免实际表没有缩小却通过资源验收。
2. **固定行为**。关闭 FIFO、增强 FIFO 和 FD，选择 8 字节邮箱和独立掩码。将每项从 msgBufId 开始连续展开 msgBufLen 次，按下表逐槽比较。拒绝空段、越界、跳号和重复。不能为了让新实现通过而同步修改固定期望。

| 实际写入顺序 | 方向 | 属性 |
|---|---|---|
| 首个 MB0 | RX | 标准 Classic CAN，ID 和独立掩码均为 0，DLC 8，开中断 |
| 后续 MB16～31 依次递增 | TX | 标准 Classic CAN，ID 和独立掩码均为 0，DLC 8，关中断 |

MB1～15 在初始化描述中不写入，保留给后续过滤。这里检查的是驱动交给 SDK 的输入。SDK 自身清 RAM、寄存器写入和真实总线过滤效果不在本次覆盖范围。

## 2　反例和复现

在 tools/can_dbc_tools 运行 `python -B -m unittest discover -s tests -p 'test_can*.py' -v`。本次 7 项全部通过，其中 test_driver_mailbox_selection 分别编译、运行四个实例。

| 输入 | 结果 |
|---|---|
| 当前四路各 17 项 | 均通过 |
| 合成 RX 一项加连续 TX 一项，或 TX 拆成两个相邻的 8 槽段 | 均通过展开检查，仅证明检查器允许等价分段 |
| 描述数 0、缺 TX、TX 长度 0 / 15 / 17、起点 15、TX 开中断 | 均拒绝 |
| 两段 TX 从 16 和 23 开始，总数正确但重复 MB23 且漏 MB31 | 拒绝 |
| RX 掩码改为 1、后半段 TX 改为扩展帧 | 均拒绝 |

另做一次隔离对照。仅在临时 config.inc 中把 TX 循环的 msgBufLen 从 1 改为 0，保持 msgNum 和各起点不变。对照两版测试时用相同断言包装打印失败表达式并返回 42。旧版四路均返回 0，新版四路均在 matches_default_layout 拒绝。临时副本未写回仓库。

## 3　初始化接口修改前的调用者清单

| 入口 | 迁移检查点 |
|---|---|
| [公共接口](../../../../src/include/ulp/can.h)和四路驱动的 .init | 当前返回 void。改签名时同步检查四个实现、函数指针及主机替身 |
| [板级普通启动与冷启动探针](../../../../src/boards/cvm0146_evb/board_cfg.c) | 普通启动后查询 status，失败路径调用 init(NULL) 屏蔽中断并清理回调。保留此语义，不能视为硬件复位。受管 START 单独复核 |
| [Shell](../../../../src/drivers/can/can_cmd.c) 和 [JCan](../../../../src/drivers/can/can_jcmd.c) | 分别检查命令失败反馈和历史入口的构建条件。存在调用点不代表当前产品启用 |
| [启动测试](../../../../scripts/tests/can_cvm0146_startup.c)、[断链测试](../../../../scripts/tests/can_cvm0146_busoff.c)、test_canif.py | 保留失败重初始化与断链用例。提取脚本依赖 static void can_init 的文本，签名变化必须同步调整 |

下一批建议先覆盖初始化失败和就绪发布，再独立压缩描述表。候选驱动仍需跑四路同一检查，并对照目标 MAP、栈与实际编程结果。本轮未编译目标、未上板。

## 附录　依据

基点 99143c3。展开规则对照 [FlexCAN SDK](../../../../src/cpu/cvm0146/sdk/drivers/flexcan/flexcan_drv.c) 第 1346～1356 行。对照旧测试可从该基点提取 tools/can_dbc_tools/tests/can_config.c。
