# CAN-09.6 控制器参数与板级绑定

## 在工作台配置

打开正式产品，进入 CAN 硬件配置。每个通道标题下的参数直接更新工程草稿。检查报文和分区后，校验工程、保存、生成并重新编译。更改波特率前应同步台架和网络其他节点。界面操作不访问运行中的控制器。

| buses[] 下的 controller 字段 | 可选值 | 默认值 | 含义 |
|---|---|---|---|
| baud | 125000、250000、500000、1000000 | 500000 | bit/s |
| sample_point | 7500、8000、8750 | 7500 | 目标采样点，以 0.01% 为单位 |
| tx_mailboxes | 4、8、16 | 16 | 从 MB16 开始连续使用的发送邮箱数 |
| irq_priority | 2、3 | 2 | 普通、低，RX 与两类错误中断共用 |

示例为一个通道的可选属性。未填写时生成器补默认值。

```json
"controller": {"baud": 250000, "sample_point": 8000, "tx_mailboxes": 8, "irq_priority": 3}
```

此时发送使用 MB16～23。MB24～31 不分配给接收。RX 仍在 MB0～15 内按 rx_budget 规划，前台队列深度保持不变。硬件对象的边界与中断向量匹配。STB 按 CAN0～3 顺序为 PTC1、PTE13、PTE23、PTE0，低电平正常，高电平待机。工作台只显示固定接线，实际引脚和收发器初始化仍由 board_cfg.c 管理。

## 生成与启动

- 三个正式产品共用参数校验。can_cfg.h 的 CANn_CONTROLLER_CFG 初始化 can_cfg_t。普通启动在 board_cfg.c 使用生成参数。Body Demo 托管配置在 comm.c 的生命周期表复用同一初始化值。没有产品配置的原始口沿用 CAN_CFG_DEF。
- 四路 canN_cvm0146.c 独立实现。旧调用者扩展字段零值沿用 75%、16 个 TX 和系统默认优先级。生成器拒绝未支持的选项。目标驱动检查参数和时序字段后才配置硬件，IRQ 使能仍由回调注册控制。
- FlexCanDrv_BitTimingCalc 按实际 APB 时钟和目标采样点计算，SJW 请求沿用 2000。采样点受时间量子离散化限制。界面不显示实测采样点，本阶段也没有验证所有时钟组合。未修改原厂 SDK。

## 参考依据

- [AUTOSAR CAN Driver，控制器与波特率配置](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANDriver.pdf#page=104) 提供对象划分参考。UFM 每路只生成一组启动参数，不支持运行时切换波特率。
- [Vector DaVinci Basic Editor](https://help.vector.com/davinci-configurator-classic/en/current/ui-client/6.2/editor/basic-editor.html) 和 [TI 的 EB tresos Studio 指南](https://software-dl.ti.com/mcu-plus-sdk/esd/PLATFORM_SW_MCAL/AM263x/10.00.00/configurator_userguide.html) 用于对照按对象编辑、检查与生成流程。
- 本地 AutoAS as-master/tools/generator/CanIf.py 第 16～49 行按网络组织 PDU。classic-platform-master/communication/CanIf/src/CanIf.c 第 164、761、831 行关联逻辑通道和控制器。UFM 将位时序放在控制器配置，CanIf 保留报文路由职责。

## 验证记录

1. Edge 调用真实 WebApi，临时修改 CAN0 为 250 kbit/s、80%、8 个 TX、优先级 3，验证 MB16～23 显示与预算试算。临时工程另存、重开、生成测试覆盖 CAN1 独立配置和两个 UDS 分支。硬件配置 15 项、工具 17 项、CanIf 5 项、驱动及板级系统 6 项通过。Body Demo 托管主机验证通过。
2. 隔离目录 outputs/can096-e3qpanj9，基线 99143c3 叠加通信相关文件。普通 Body Demo Keil AC6 全量构建 0 错误、0 警告。映射地址 0x8A0 和 0x8A8 各有 8 字节控制器配置，核对 HEX 与 PFlash 回读，两路均为 500 kbit/s、目标 75%、16 个 TX、优先级 2。
3. 原 TurnLamp 镜像双读一致，保留 HEX 未覆盖字节后一次烧录。完整 1 MiB 回读一致，SHA-256 为 d78e6f09f1f0dab62b7cf056689de893ba4ec344974e1be59ed8a18536cc14c6。保留新固件。
4. Kvaser CH1、CH2 分接 CAN0、CAN1，187 帧无错误帧，两路 err_events 采样均为零。0x180、0x182、0x280、0x281、0x282 周期中位数分别为 50.08、100.10、100.10、100.10、500.63 ms。发送 0x120 与 0x221 关闭命令和 0x220 DENY 后，命令有效，停发后超时且授权回到 UNKNOWN。

未实测非默认时序和优先级、CAN2/3 外部总线、托管启动及 Bus-Off。未对实际位时序作示波器测量。
