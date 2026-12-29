# CAN-09.7 配置工具收尾与架构评审

## 结论

保留四个独立 CVM0146 驱动文件。控制器参数和报文分配由 PC 工具生成，板级负责物理接线与启动顺序。Bench 与正式 EVB 分开选择路由。当前三个正式产品的生成文件均通过 check，本阶段未改变产品 JSON、生成 C/H 或原厂 SDK。

## 已修复的问题

| 位置与复现 | 风险 | 处理与验证 |
|---|---|---|
| [Session._import_bus](../../../../tools/can_dbc_tools/can_dbc/session.py) 设置 250 kbit/s 后重选 DBC | 原实现重建整个通道，生成时会退回默认 500 kbit/s | 重新选择同一路径只重新读取。换文件保留控制器、默认超时和保留 ID。新文件有原节点时继续使用，否则选择首个节点并提示。不同文件重置报文覆盖项，需复核方向、周期、超时和绑定。临时工程已验证保存、重开、生成与 check |
| [硬件页](../../../../tools/can_dbc_tools/can_dbc/webui/app.js) 把 TurnLamp 报文改成 RX，邮箱仍可分配 | 试算成功容易被理解为正式工程可生成 | 同一份解析结果分别用于候选试算和正式硬件校验。正式检查使用工程预算与产品约束，独立返回 productError。试算仍可查看和导出。完整应用信号校验仍通过“校验工程”执行 |
| [EVB 配置头](../../../../src/tasks/cvm0146_evb/canif_cfg.h) 仅凭 CONFIG_DBC 选择正式表 | 关闭 EVB_RTE 时 Makefile 不链接正式表，Bench 缺少 canif_cfg_ports 和 canif_cfg_routes。Product B 的自有表也会被错误别名影响 | 仅 DBC 与 EVB_RTE 同时开启才引用正式表。其余构建由 [产品适配器](../../../../src/tasks/cvm0146_evb/canif_cfg.c) 按开关提供需要的对象。四种非 RTE 组合、Product B 和正式 EVB 回归通过 |
| [双矩阵业务测试](../../../../tools/can_dbc_tools/tests/test_matrix_swap.py) 编译生成目录内全部 C 文件 | 纯业务测试意外带入板级头文件，原始和变体矩阵都无法编译 | 业务测试只排除两个板级配置源文件。正式表另由硬件导出、产品启动及 ISO-TP 联测覆盖 |

## 路由选择

下表适用于开启 CanIf 的通用 EVB。关闭 DBC 时不启用 EVB_RTE。

| EVB_RTE | DBC | UDS | 通道与路由 |
|---|---|---|---|
| 开 | 开 | 开 / 关 | generated/canif_tables.c，8 / 6 条精确路由 |
| 关 | 开 | 开 | Bench，先匹配 CAN0 两条诊断路由，再分发两路 DBC 数据帧 |
| 关 | 开 | 关 | Bench，每路一条数据帧路由，各有独立接收栅栏 |
| 关 | 关 | 开 | 仅 CAN0 物理与功能诊断请求 |
| 关 | 关 | 关 | 仅通道，无接收路由 |

Bench 保留按通道送入 DBC 解码的兼容行为。正式产品的精确 ID 表不能复用于另一套报文矩阵。Product B 测试自己提供 CAN3 业务和 CAN0 诊断表。

## 数据所有权与精简判断

| 内容 | 维护位置 | 处理 |
|---|---|---|
| ID、帧格式、DLC、信号 | DBC | 工程仅覆盖节点方向和时序，关闭的报文不分配邮箱 |
| 波特率、目标采样点、TX 数、IRQ 优先级 | 工程 buses[].controller | 由 can_cfg.h 给普通启动和托管生命周期共用，原始调试通道保留默认值 |
| 接收预算和掩码 | 工程 rx_budget、PC 规划器 | 预算与物理分区分开。驱动负责寄存器编码、冻结和邮箱启停 |
| STB、引脚复用、待机失败处理 | board_cfg.c 与 CanTrcv | 不接受 DBC 覆盖物理接线。GPIO 写入成功只代表请求被接受 |
| 队列、路由、接收栅栏 | 产品静态分配，CanIf 管理运行时读写 | 保留中断到前台交接及整帧校验。生成表引用同通道栅栏，不为每个 ID 复制队列 |
| 诊断地址与协议处理 | 产品 canif_cfg.h 与 comm.c | 工具读取诊断常量，编译时核对。保留发送失败回调和诊断优先级 |
| ComM 请求、CanSM 生命周期 | Body Demo 产品侧 | 继续显式绑定。DBC 不决定启动、停机、唤醒或故障恢复策略 |

## 保留的评审项

1. webui/app.js 的 STB 显示表与 board_cfg.c 当前一致，但两处独立维护。后续换板应加入接线一致性检查。目前不要根据界面文字推断实际引脚电平。
2. 通用 EVB 的两套 UDS 条件分支重复了部分控制器声明。两者来自同一个生成输入，编译时只选一个分支。暂时保留完整分支便于对照邮箱与 ID，不手改生成文件。
3. 普通启动 start_can_port 检查状态读取是否成功，冷启动探测还检查 ERROR_ACTIVE。两条路径的准入条件有差异。普通启动能否接受被动错误状态需要产品策略确认。本次未改变启停和故障处理。

## 验证边界

- 本地隔离目录 outputs/can097-c39079e9。首轮完整回归发现双矩阵和 Product B 失败。补入非 RTE 链接测试后，最终 python -B -X utf8 -m unittest discover -s tests 在 tools/can_dbc_tools 下通过 60 项，另有 scripts.tests.test_isotp_tp1 两项通过。
- Edge 无头页面接入真实 WebApi，使用临时工程并替代文件选择框。确认修改波特率、替换 DBC、TurnLamp 非法 RX 提示、恢复 TX、生成与重开。未测试原生文件对话框。
- ArmClang 对 Bench 与正式 EVB 分别编译 canif_cfg.c、comm.c，共四个对象。主机测试实际链接并执行四种非 RTE 组合。未进行完整 Keil 链接、烧录、实车或 Bus-Off 注入。CAN-09.6 的板测记录只适用于该阶段镜像。
