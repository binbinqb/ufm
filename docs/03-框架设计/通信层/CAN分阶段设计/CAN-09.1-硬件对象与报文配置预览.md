# CAN-09.1　硬件对象与报文配置预览

[阶段索引](README.md) · 已接入现有 CAN / DBC 工作台和命令行。只读预览使用当前工程，包括尚未保存的方向修改。预算和诊断选择只用于试算，不写回工程。原来的“生成 C 代码”仍只处理原有产物，不会安装本页规则。

## 1　工程师怎样核对一条报文

从仓库根目录运行以下命令，打开下方“CAN 硬件预览”。

~~~powershell
python -B tools/can_dbc_tools gui src/tasks/cvm0146_evb/config/cvm0146_evb.json
~~~

1. 查看 CAN0～3 的汇总。未配置、已有通道但无启用帧、仅发送三种情况分开看。上方编辑区是选中 DBC 的数据，下方汇总还可能包含诊断，因此数量可以不同。
2. 默认每口 16 个 RX 邮箱，CAN0 有 6 个接收 ID 和 5 个发送 ID。诊断 0x7DF、0x7E0 独占 MB0、MB1。0x7E8 是发送响应。EXT 0x1A000020 来自 DBC，不按名称识别为 UDS。
3. 将预算改为 5。0x100 和 0x110 共用 MB2，基值为 0x100，掩码为 0x7EF。两个标准 ID 只有位 4 不同。比较其余 10 位可以精确覆盖这两个 ID。两条业务路由仍须分开。
4. 将预算改为 4。本轮无损分组仍需 5 条。工具保留报文和候选逻辑规则供排查，该口全部 RX 显示未分配，不静默扩大接收范围。
5. 在工作台定位 CAN1，核对 0x240 和 0x251。每个物理口从自己的 MB0 开始。TX 显示共享 MB16～31，实际由驱动选槽，不给每个发送 ID 分配永久槽号。

当前板上仍是 MB0 默认接收。页面只显示候选逻辑掩码，不提供可直接写寄存器的值。IDE 与 RTR 作为匹配条件单独处理，首版只规划 Classic CAN 数据帧。

## 2　配置数据如何分层

| 层次 | 本版数据和判断 | 后续输出 |
|---|---|---|
| 物理控制器 | CVM0146 CAN0～3，每口独立编号。预算 1～16 暂统一应用于各口 | can_cfg.c/h 的通道、时序和容量 |
| 接收硬件对象 | 每条候选规则包含格式、基值和掩码，一条规则可对应多个报文 | can_cfg.c/h 的 RX 描述与过滤器 |
| 发送硬件对象 | 当前保留共享发送区。发送报文数量不决定邮箱数量 | can_cfg.c/h 的 TX 范围及报文清单 |
| 协议报文 | 方向、帧格式、总线 ID、DLC、名称、来源分别保留。硬件合并不合并协议入口 | canif_cfg.c/h 的静态路由和回调绑定 |
| 验证 | 检查 DBC 工程、冲突、预算和诊断来源。未接入完整产品生成校验 | 正式生成前再核对输出归属、手写部分和构建输入 |

**索引规则**　区分物理通道号、线上 CAN ID、软件报文标识、硬件对象和物理邮箱。当前界面直接显示候选邮箱，尚未为 UFM 新增运行时句柄。软件报文标识不得由分组后的邮箱号推导，否则更改预算就会改变上层接口。

**来源规则**　沿用已有的节点方向和人工覆盖，off 不参加规划。reserved_ids 只做冲突校验。自动模式仅识别仓库内 EVB 工程配套的 cvm0146.config 和 Product B 测试工程，诊断地址解析自 canif_cfg.h。另存、复制或使用其他预设时应明确选择诊断来源。Product B 的 DBC 只有 CAN3，诊断 CAN0 独立加入。通用诊断端点编辑和无 DBC 的独立工程仍待实现。

**分组规则**　先精确，超预算才合并。每次只合并同格式、同掩码、基值仅差一个有效位的两组。去掉该位后，覆盖集合恰为原两组的并集。诊断组不参加合并。按固定次序贪心选择，失败说明本算法未找到满足预算的分组，不证明没有其他解。未放开额外匹配。

## 3　命令行和验证

~~~powershell
python -B tools/can_dbc_tools hardware src/tasks/cvm0146_evb/config/cvm0146_evb.json --rx-budget 5
python -B tools/can_dbc_tools hardware tools/can_dbc_tools/tests/product_b/project.json
~~~

输出 JSON。端口按物理号排列，规则基值和掩码用整数。默认 --uds auto，evb 强制试算 EVB 的 CAN0 端点，off 排除诊断。退出码 0 表示当前规划通过，1 表示预算不足，2 表示输入或工程错误。硬件检查与旧 validate、generate 命令目前独立。

- [新增测试](../../../../tools/can_dbc_tools/tests/test_hardware.py) 5 项通过，含穷举全部 2048 个标准 ID、预算失败、稀疏通道、未保存方向、仅 TX、复制工程和其他产品。原 test_tool.py 17 项通过。
- 在无头 Chrome 中接入实际 Session 与 WebApi，验证预算 5、预算 4、定位 CAN1、排除诊断。未启动原生 pywebview 窗口，未烧录。命令行预算 5、4、0 分别返回 0、1、2。
- 下一批先在隔离目录输出可读的 can_cfg.c/h，检查生成两次一致、失效输入不覆盖旧结果、TX Only 不误开 RX。正式驱动接入前不改变板上默认过滤。

## 附录　参考源码与配置工具

本地走读基点 206daa9。[预览模型](../../../../tools/can_dbc_tools/can_dbc/hardware.py) 复用[工程解析](../../../../tools/can_dbc_tools/can_dbc/project.py)。本地 AutoAS 的 as-master/tools/generator/CanIf.py 第 14～45、202～246 行按网络组织收发 PDU 和硬件对象引用。UFM 保留本节点接收关系与显式关闭，不把所有其他节点发送的报文自动纳入 RX。

| 参考 | 采用的设计取舍 |
|---|---|
| [AUTOSAR CP R24-11 CAN Driver，硬件对象](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANDriver.pdf#page=95) 与[接收过滤](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANDriver.pdf#page=126) | 分开表示控制器、CanHardwareObject 和 CanHwFilter。HRH 表示接收硬件对象句柄，不假定跨平台等同于物理邮箱号 |
| [CAN Interface RX PDU 引用](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANInterface.pdf#page=207) 和 [TX 缓冲与 HTH](https://autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANInterface.pdf#page=46) | RX PDU 引用 HRH，TX PDU 经 CanIfBufferCfg 关联 HTH。UFM 先显示对应关系，不引入完整 AUTOSAR 调用栈 |
| [Vector DaVinci Configurator Classic 6.3](https://help.vector.com/davinci-configurator-classic/en/6.3/user-manual/fundamentals/davinci-configurator.html) | 参考参数视图、校验反馈与自动化思路。桌面和命令行共用同一模型 |
| [TI 的 EB tresos Studio MCAL 配置指南](https://software-dl.ti.com/mcu-plus-sdk/esd/PLATFORM_SW_MCAL/AM263x/09.00.01/configurator_userguide.html) | 参考工程检查与代码生成分步操作，先显示候选和错误，再决定是否导出 |

商业工具仅查阅公开说明，未运行其授权软件。此功能不提供 ARXML 导入导出，也不宣称符合完整 AUTOSAR 规范。
