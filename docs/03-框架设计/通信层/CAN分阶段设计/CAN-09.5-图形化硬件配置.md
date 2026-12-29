# CAN-09.5 图形化硬件配置

## 如何使用

在仓库根目录执行以下命令。

```powershell
python -B tools/can_dbc_tools gui src/tasks/cvm0146_evb/config/cvm0146_evb.json
```

1. 打开“CAN 硬件配置”。按通道、RX、TX、诊断或合并滤波筛选，也可以搜索 ID、报文名或 MB 编号。点击 DBC 报文会在上表定位方向和时序。关闭的报文从硬件表移除，在上表可重新启用。
2. 保持“按产品配置”，将每路 RX 预算从 16 调到 5。金色 MB2 表示多条报文共用，点击可查看 0x100、0x110。标准 ID 的逻辑基值为 0x100，掩码为 0x7EF，IDE 和 RTR 另外比较。两条 CanIf 路由仍分别精确匹配。TX 使用 MB16～31 共享区。
3. 将预算降到 4，CAN0 无法无损分组，界面保留报文并提示错误，禁止应用。点击“恢复工程值”撤销试算。该按钮只重置试算控件。
4. 需要正式修改时，选择有效预算，点击“应用预算到工程”，再校验、保存、生成 C 代码。应用只改内存中的草稿。校验和正式生成读取工程值，试算不会自动生效。单独导出候选文件仍在隔离目录进行。

## 参数与限制

- 正式参数为工程根节点 rx_budget，整数 1～16，缺省 16。每路使用同一上限，预算不会改变物理 RX/TX 分区。EVB 和 Body Demo 可配置，纯发送 TurnLamp 与无正式硬件配置的工程不接受此字段。
- EVB 按产品预览带 UDS 的分支，另存后也按 hardware_profile 识别。应用前检查有诊断、无诊断两种分配。诊断试算菜单只用于对比，地址仍来自产品 canif_cfg.h。切换实际诊断功能仍由 CONFIG_UDS 完成。
- CAN ID、DLC 与帧格式从 DBC 读取。邮箱编号与掩码自动规划。界面没有开放任意掩码、固定邮箱号、波特率或寄存器编辑。命令行 hardware 与 hardware-export 默认读取工程预算，--rx-budget 仅覆盖本次试算。

## 设计参考

| 资料 | 采纳的设计 |
|---|---|
| [AUTOSAR CAN Driver 的硬件对象与滤波配置](https://www.autosar.org/fileadmin/standards/R21-11/CP/AUTOSAR_SWS_CANDriver.pdf#page=97) | 分开展示控制器、邮箱、过滤基值和掩码。UFM 的物理 MB 编号只用于 CVM0146。 |
| [Vector DaVinci Basic Editor](https://help.vector.com/davinci-configurator-classic/en/current/ui-client/6.2/editor/basic-editor.html) | 从硬件对象定位到配置项，复用已有的报文编辑入口。 |
| [TI 的 EB tresos Studio 指南](https://software-dl.ti.com/mcu-plus-sdk/esd/PLATFORM_SW_MCAL/AM263x/10.00.00/configurator_userguide.html) | 工程检查与生成分步，预算不可行时先定位到通道。 |
| 本地 AutoAS as-master/tools/generator/CanIf.py 第 16～40 行 | 按网络区分 RX、TX PDU。 |
| 本地 openAUTOSAR classic-platform-master/communication/CanIf/src/CanIf.c 第 761、831、1095～1098 行 | 明确发送缓冲与硬件对象引用、接收句柄映射。界面区分共享发送区和接收邮箱。 |

本阶段没有实现 AUTOSAR ECUC 或 ARXML 导入导出。

## 验证范围

使用临时工程验证预算 5 保存、重开、生成和 check，预算 4 拒绝且保留原值。Edge 无头测试通过桥接调用真实 WebApi，覆盖试算、应用、邮箱筛选、报文定位及诊断试算恢复。没有通过原生窗口验证文件选择框。未改产品 JSON 和正式生成文件，未编译或烧录试算配置。
