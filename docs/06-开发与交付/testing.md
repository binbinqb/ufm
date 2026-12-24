# 验证手册与验收清单

[第七批离线审查](阶段验证/stage7.md)已通过 7 项构建工具测试、24 项主机测试、核心 C 语法检查、Bench 和 EVB 生成一致性检查及独立包复建。板上结果统一填入[联调记录](../07-评审与验证/验证记录/board-test-2026-12-21.md)。

## 第七批归档后的补充检查

当前工作树通过 9 项构建工具测试和 24 项通信及生成器测试。新增断言放在已有的 [CanIf 故障用例](../../tools/can_dbc_tools/tests/canif_faults.c) 中。模拟 CAN0 和 CAN3 使用相同 ID，CAN3 连续六轮先入旧帧、重新使能、再入新帧。检查跨队尾后的通道号、数据、时间戳和分发次数，同时验证重复通道号、指向未启用通道的路由会被拒绝。EVB 产品仍按 CAN0、CAN1 接线。

在仓库根目录使用新版脚本检查已有交付包，保留第七批 ZIP 原样。

~~~powershell
python scripts/check_evb_export.py outputs/evb-20261221-stage7/standalone --manifest
~~~

本次核对了 406 个清单文件及 109 个工程条目。清单模式检查列出的文件是否缺失、改动、重复或越出包目录，允许新增编译产物。先用归档的 SHA256.txt 核对 ZIP，包内清单本身无法证明来源。普通 make export 没有该清单，沿用原命令。

## 当前可重复的主机检查

运行 `python -B -m unittest discover -s scripts/tests`。EVB 开关用例在临时目录生成配置头，覆盖 ADC、UART、DMA、命令、工具链和未选中的驱动。检查 1、0、空值、错拼、值前后空格及等号前空白，检查头文件缺失宏、重复宏、宏值不一致和关闭后残留宏。另有数值 1、带空格的板名、关闭项和旧平台配置的正例。

从仓库根目录运行。需要 Python、[工具依赖](../../tools/can_dbc_tools/requirements.txt)、主机 GCC、GNU Make 和 lxml。先检查后生成，避免覆盖待分析差异。每步确认退出状态和诊断信息。

~~~powershell
python -m unittest discover -s scripts/tests
python tools/can_dbc_tools check
python tools/can_dbc_tools check src/tasks/cvm0146_evb/config/cvm0146_evb.json
gcc -std=c99 -Os -Wall -Wextra -Wconversion -Wshadow -Werror -pedantic -Isrc/include -fsyntax-only src/mid/dbc/dbc_comm.c src/mid/dbc/dbc_rx.c src/mid/dbc/dbc_tx.c
Push-Location tools/can_dbc_tools
python -m unittest discover -s tests
Pop-Location
~~~

现有用例见 [核心测试](../../tools/can_dbc_tools/tests/test_dbc_comm.py) 和 [工具测试](../../tools/can_dbc_tools/tests/test_tool.py)。下面是首版验收目标，不能按当前主机用例总数推断全部覆盖。执行结果另记于 [评审记录](../07-评审与验证/review.md)。

## 功能用例

| 编号 | 操作 | 可观察的通过条件 |
|---|---|---|
| B1 | 产品目录迁移前后分别干净生成工程 | 源文件、宏、头文件指向、链接段差异可解释。导出到另一目录后独立编译 |
| B2 | Debug 开命令、Debug 关单条命令、Release 关总开关但保留旧子开关 | 命令按组合裁剪。查工程清单、MAP 和注册段，确认无 Shell 解析器、历史缓冲和命令入口，产品 UART 仍可用 |
| B3 | CAN0 与 CAN3，另测仅诊断、未启用驱动、重名预设 | 无虚构通道和越界。非法组合明确拒绝，合法组合只链接需要的绑定 |
| I1 | 第二路注册失败、缺失必要 DBC 配置、非法时间参数 | 上层能识别失败通道。前一路回调按策略撤销，依赖功能不运行，重试无旧帧 |
| Q1 | RX 满、读写回绕、同轮新中断 | 不覆盖未消费帧，时间戳与数据一致，丢弃有记录 |
| Q2 | 禁用 DBC 后排入旧帧，重启后第一帧为诊断，第二帧为新 DBC | 旧帧不执行，诊断只收一次，新 DBC 放行，监听不改变协议归属 |
| Q3 | 同 ID 周期、显式、周期，混入不同 IDE 和 RTR，再填满 TX | 不跨同 ID 显式边界覆盖，不串帧，满时仅允许合法替换 |
| Q4 | 邮箱忙、持久驱动错误、Bus-Off、恢复 | 忙时保留队首，拒绝和丢弃可区分，异常不会无提示永久阻塞。恢复不盲发旧事件 |
| D1 | 0、8、超长 DLC，错误 IDE、RTR、未知 ID、非法字段 | 以帧类型和矩阵长度判定。非法输入不发布部分数据，不刷新旧数据有效期 |
| D2 | [时序表](../03-框架设计/基础与运行/runtime.md) 所有时间点及 32 位回绕 | 边界等于超时即失效。时间戳 0 附近可正常工作，禁用撤销仅通知一次 |
| D3 | 20ms 周期延迟 43ms、手动发送、重试后输入变化 | 不补发历史状态，显式成功消除多余挂起，重试使用最新值 |
| D4 | Pot1Permille 输入 1200、70000，再恢复合法 | 失败不提交同帧任何字段，不以截断值发送。恢复后可提交 |
| U1 | 连续两个诊断请求、功能寻址多帧、同数值扩展帧 | 合法请求逐次消费，非法请求不进入服务，标准诊断不重复送 DBC |
| A1 | 请求和权限分别超时、S2 按下和松开 19/20ms | 未稳定前不跳变。远程失效且稳定按下只开启第 0 路，稳定松开后关闭 |
| A2 | 周期 0、1、合法周期、点亮时长为 0 或等于周期 | 无除零，三路闪烁同相，非法闪烁不影响独立 ON |
| A3 | 首次 ADC 前发送、权限恢复、禁用时已有待发帧 | 先记录基线行为。按产品批准的策略验收，未定前标为待决 |
| H1 | 实板复位、引脚回读、总线峰值、NVM 写入和看门狗同时运行 | 对照板级定义及产品时限核验，不用 LED 引脚证明真实负载电流 |

### D1～D4 当前证据

第 12 阶段用 Host 锁定非法 DLC 不续命、同轮到期与新帧交接、20/43 ms 周期相位、10/50 ms 退避、显式接管和非法物理值整帧拒绝。用例入口及断言见 [DbcComm 时序审计](阶段验证/dbc-timing-audit.md)。[10.8 台架](../07-评审与验证/验证记录/board-test-2026-12-21.md) 验证稳态周期、常规收发及停发到首条 OFF 反馈；它不替代精确时序、真实排队或 Bus-Off 的目标测量。

## 测量与放行

记录版本和工作区差异、目标板、矩阵、预设、工具链版本、优化级别、输入流量、持续时间、预期、实测、证据路径和结论。迁移前后条件一致。Debug 与 Release 的差异另列，避免把裁剪收益误算成算法优化。

| 项目 | 从哪里取证 | 判断依据 |
|---|---|---|
| Flash 和静态 RAM | 目标 MAP、符号大小、只读和可写段 | 看对象实际布局、重复缓存和调试字符串 |
| 栈与堆 | 链接配置、峰值测量、嵌套中断路径 | 给出可用余量。局部快照也要计入 |
| CPU 与排队 | 周期测量、总线记录、队列高水位、丢弃数 | 比较最长循环、最大帧龄、故障时响应与产品时限 |
| 版本可复现 | 干净工作副本生成、导出包重建 | 预设、生成结果、目标文件和交付说明一致 |

资源示例只用于估算。若帧 16 B、时间戳 4 B、布尔值 1 B，当前单路队列数组为 33×16 + 33×4 + 16×16 + 16 = 932 B，不含通道其余成员。目标尺寸、时限和允许丢帧策略待实测与产品约束确定。任何未测项都不能标记通过。

## 底层整改回归

在仓库根执行以下命令，使用 Python、GCC 和临时目录，无需修改当前产品配置。

~~~powershell
python -B -m unittest discover -s scripts/tests
Push-Location tools/can_dbc_tools
python -B -m unittest discover -s tests
Pop-Location
~~~

[系统测试](../../scripts/tests/test_sys_runtime.py) 编译真实 `sys_timer.c`、临界区头和从 `sys.c` 提取的 `sys_update` 函数体。模拟 CM0、CM3、CM4 的寄存器，分别开启和关闭调度入口的定时器分支。关闭时仍单独编译定时器以测其自身逻辑，不证明最终链接裁剪。板级模拟逐路注入 CAN0～3 状态失败，再全部恢复。通信回归检查前台一次 200 ms 间隔、无控制台启动故障、队列峰值、BUSY 跨零和离线。

[sys_monitor.c](../../scripts/tests/sys_monitor.c) 直接编译真实 `sys_monitor.h`，验证时间戳 0 的首次故障、持续失败不重复计数、恢复、再次发生、计数饱和，以及周期差回绕、微秒向上取整、未知频率不清旧值和极端换算饱和。[uds_elapsed.c](../../tools/can_dbc_tools/tests/uds_elapsed.c) 把批量推进和逐 `Uds_Tick()` 的计时器值、时间戳及 500 ms 后先超时再接收会话请求的顺序逐项比较。EVB 启动模拟还断言启动故障记录、逐 CAN 端口的 bus-off 首次/恢复时刻、PWM 写失败及恢复和采样组无效记录；它不替代真实 DWT 计时或板级中断抢占测试。

本轮主机结果：`scripts/tests` 23 项、`tools/can_dbc_tools/tests` 31 项通过。隔离副本用 Keil/ArmClang 全量重建 EVB 和转向灯两个产品均 0 error、0 warning；这只是目标编译证据。真实 Shell 输出、Flash 擦写、双 CAN 满载、中断和休眠下的时延、栈水位与复位策略仍须按 [底层整改记录](../07-评审与验证/low-level-remediation.md) 在板上测量。

### 板测补充（2026-12-22）

在隔离 EVB 上用 J-Link、COM4、Kvaser Hybrid 两个物理端口（CAN0/1，500 kbit/s）测了第二阶段观测。[原始记录](../07-评审与验证/验证记录/board-test-2026-12-22-lowlevel.md) 包含备份、采集脚本、快照和仍开放项。空载 loop 最大 1390 µs；15 次 `help` 输出导致 109 ms 最大前台间隔（一条 `CANIF tx 0` 输出即可到 24.7 ms）；连续 UDS 请求与双 CAN 近满载注入时最大间隔仍为 2 ms，双 CAN 的 `rx_peak=4/4`（容量 32）、`rx_drop=0`。从 `main` 断点后填图样测得整段栈最多 1336 B / 2048 B（调试器暂停也算入，属观测上限）。CAN0 STB 拉高实际触发了 `comm_faults[0].bus_off` 的进入/恢复记录，恢复正常场景无误报。

这证明插桩和基本压力路径可用，也把“控制台输出可能追上 20 ms 节拍”变成实测事实。产品确认 Shell 仅供调试，暂不整改这个输出，也不以它作为量产实时性判据；L04、L05 仍需在关闭 Shell 的配置下设定最大响应时间并复测后才能判通过。NVM 写/擦除、启动/ADC/PWM 的真实故障注入、长时间稳定和看门狗联动没有测量。
