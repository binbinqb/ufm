# CAN-09.4 EVB 诊断与 TurnLamp 纯发送

## 配置与职责

| 工程 | 正式生成文件 | 运行策略 |
|---|---|---|
| evb_body_demo | can_cfg、canif_cfg | 保留 CAN0/1 三条接收路由 |
| cvm0146_evb | can_cfg、canif_tables | 按 CONFIG_UDS 选择 8 条或 6 条精确接收路由 |
| turn_lamp | can_cfg、canif_cfg | CAN0 仅发送，零条接收路由 |

三个工程从各自 JSON 的 hardware_profile 选择产品。工具在正式 generate 时产出 C/H 和 Makefile，check 核对现有文件。候选导出不参与编译。

通用 EVB 的手写 canif_cfg.h 仍定义诊断地址。生成器读取它，编译时校验地址一致性。开启 UDS 时，CAN0 的 0x7DF、0x7E0 使用独立接收邮箱，0x7E8 用于响应，发送失败交给诊断回调。关闭后滤波表、路由和失败回调一起裁剪。CAN0 四条 DBC 路由包含两个扩展 ID，CAN1 两条，每个通道的 DBC 路由共享一个栅栏。手写 canif_cfg.c 保留故障采样、必需端口掩码和未启用 DBC 时的配置。可选 CAN2/3 维持板级默认行为。

TurnLamp 只允许 CAN0 且至少有一条发送报文。板级在待机期间先初始化控制器，再调用生成的安装函数，最后检查状态并请求 NORMAL。disable_rx 在冻结期间清空接收邮箱和标志，保留 TX 分区、状态采样与错误处理。四路驱动均拒绝在 RX 已有回调时改动邮箱。原 filt(NULL, 0) 仍表示全接收。缺少必要操作或安装失败会走启动失败路径。

## 验证

- 主机覆盖四路驱动的接收所有权、关闭 RX、恢复全接收，TurnLamp 按键与总线，EVB 初始化与收发，ISO-TP 产品联测及 UDS 开关两套生成配置。为运行 EVB 联测，将旧 ADC 桩更新为 adc_read(dev, name)。
- 使用隔离目录 outputs/can094-lch7wmvv，基线 99143c3 叠加通信改动。TurnLamp Keil AC6 全量构建零错误零警告，映射文件确认安装函数、关闭接收函数与通道实例已链接。
- CVM0146 EVB 接 Kvaser，CAN0 500 kbit/s。原镜像双读匹配 CAN-09.3，保留 HEX 未覆盖字节，烧录一次，完整 1 MiB 回读一致。新镜像 SHA-256 为 92b57a8b4c1c4e84629b378c1fb87b955f0e0c6afaa9a6c0b3d4190da03f5ef3。
- 注入前、期间、结束后分别采集 1、1.2、1 秒。注入标准数据帧 0x120 与扩展数据帧 0x1A000010。收到 0x182 共 32 帧、0x183 共 64 帧，注入期间周期中位数为 100.15 ms 和 49.82 ms。未观察到错误帧。运行后读取 received、rx_drop 和驱动 err_events 均为零。
- 本轮未烧录通用 EVB 或 Body Demo，未验证实板 UDS、CAN2/3 外部总线、Bus-Off 或功率负载。保留 TurnLamp 固件。未修改原厂 SDK。
