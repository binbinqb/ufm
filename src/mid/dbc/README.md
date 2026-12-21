# CVM0146 DBC 台架示例

[ULP8 CAN / RTE 设计与验收](DESIGN.md)

从仓库根目录执行以下命令。工程配置和工具说明见 [can_dbc_tools](../../../tools/can_dbc_tools/README.md)。

~~~powershell
python tools/can_dbc_tools generate
python tools/can_dbc_tools check
~~~

生成文件位于 generated/，由 Makefile 引入。不要手工编辑。每个通道独立生成一组文件（即使多个通道共用同一个 DBC，也各自生成一份带通道前缀的代码）：

| 文件 | 内容 |
| --- | --- |
| `dbc_generated_canN.h/.c` | 该通道 DBC 的 cantools 编解码代码，类型和函数都带 `dbc_generated_canN_` 前缀 |
| `dbc_binding_canN.h/.c` | 该通道的 DbcComm 绑定：`dbc_canN` 实例、报文数据/计数、超时与发送函数 |
| `dbc_bindings.h/.c` | 所有通道的汇总入口：`dbc_bind_init/run/receive` 和 `dbc_bind_enable_rx/tx` |

CONFIG_DBC_BENCH=y 时，../../tasks/cvm0146_evb/canif_cfg.c 使用示例专有的 BenchRequest 和 BenchReply 字段。换用业务 DBC 时关闭该宏，按业务需求设置发送信号。

按 CVM0146 开发板（CVA-CVM014x-EVK-003 v2.0）资源设计的板级 CAN0/CAN1 DBC 是
[cvm0146_evb_can0.dbc](../../tasks/cvm0146_evb/config/cvm0146_evb_can0.dbc) 和 [cvm0146_evb_can1.dbc](../../tasks/cvm0146_evb/config/cvm0146_evb_can1.dbc)，
工程配置为 `src/tasks/cvm0146_evb/config/cvm0146_evb.json`，设计说明见
[EVB 产品说明](../../tasks/cvm0146_evb/README.md)。EVB 与 Bench 分开生成。Bench 继续使用 `dbc_example.dbc` / `generated/`。

CAN0 和 CAN1 均使用经典 CAN、500 kbit/s、标准帧。台架用 0x100 发送 8 字节 BenchRequest。两路独立保存最后一次有效值，超时为 1000 ms。CANIF 查看状态，CANIF send 0 或 CANIF send 1 手动发送对应总线的 0x180 BenchReply，超时后仍可手动发送最后一次有效值。没有周期发送。Voltage 和 Temperature 是测试输入，未连接物理 ADC。

示例请求数据为 63 00 CD FF 1D 00 12 34，表示 12.375 V、-12.75 °C、计数 13、使能 1、标签 0x1234。CAN0 响应 34 12 1D 00 5D 01 00 C6，CAN1 响应 34 12 3D 00 5D 01 00 C6。

## 台架回归

在独立台架上连接 Kvaser CH1 到 CAN0、CH2 到 CAN1。Windows 安装 Kvaser CANlib、Python cantools 和 pyserial。关闭占用串口的软件，从仓库根目录执行以下命令。

```powershell
python scripts/check_cvm0146_dbc.py --port COM4
```

脚本主动发送测试帧，包括短帧、超出范围的测试值和 CAN0 TesterPresent。它比较响应的原始字节和物理值，并核对无效帧计数与接收超时。

## 接收接口与迁移

绑定在前台调用 `DbcComm_TryReceive`。同一实例的接收、使能和周期调度须串行执行。
生成器只提供描述符与解码器，通用层按通道、ID 和 IDE 一次线性查找。禁用接收、远程帧、DLC 超过 8 或没有匹配时直接返回 false。
匹配后的 tryUnpack 先检查精确 DLC 和 DBC 范围，全部通过才发布新值并返回 true。只有 true 才重置该报文的超时。
生成的 invalid_count 只统计到达解码器后被拒绝的帧。框架不负责解释应用枚举、诊断策略或直接调用 RTE。

发送和接收描述符分别通过 tryPack 和 tryUnpack 返回处理结果。使用 dbc_bind_init(dbc_send, &failedNode) 注册发送函数。返回 false 时检查 failedNode，禁止进入通信调度。无需定位通道时可传空指针。直接初始化时调用 DbcComm_Init(obj, send)；没有发送报文时可传空发送回调。结构体布局已变更，请重新生成绑定并完整编译。
工程生成器仍要求同一通道 ID 数值唯一。接收内核可区分 IDE，当前工具未开放同 ID 混用。

默认 CVM0146 工程使用 src/tasks/cvm0146_evb/generated。本文上方的 generated 和 CANIF send 命令适用于切回旧 bench 的配置。

## 初始化与运行约定

- 调用 `DbcComm_Init` 前，每个方向绑定等长的只读配置表和运行状态表，两张表的同一下标对应同一条报文。运行时保持绑定不变。初始化后检查 `obj->initialized`。数组缺失、节点越界或计时参数无效时，该实例停止收发，修正配置后可重新初始化。
- 周期、超时、帧龄和经过时间均用整数毫秒，核心不做频率换算。周期和超时为 0 时分别关闭周期发送和超时检测。DBC 工程配置仍接受 0～65535 ms；核心字段为 uint32_t。
- 使能后的第一个 tick 触发首次周期发送。打包函数须填写完整报文，帧 ID 必须与发送配置一致。底层繁忙时等待 10 tick，离线时等待 50 tick，重试时重新打包。
- 接收失效回调执行时 `hasValid` 已清除。超时失效时 `isTimeout` 为 true，关闭接收时为 false。回调只在有效数据失效时触发一次，回调中不要重入同一实例。

## 收发拆分后的集成

将 dbc_comm.c、dbc_rx.c 和 dbc_tx.c 一起加入构建，重新生成所有通道并完整编译。旧的 DbcComm_Run 和 dbc_bind_run 仍按一次一个 tick 执行。使用分离调度接口时不能再同时调用旧调度入口。

- 接收先调用 dbc_bind_rx_elapsed 推进已有报文的计时，再用 dbc_bind_receive_aged 交付帧。单位为毫秒。过期帧在解码前丢弃。队列帧龄和调度间隔按小于 2³¹ ms 设计。应用信号 updated_ms 仍表示同步时间。
- 发送用 dbc_bind_tx_elapsed 推进周期。错过多个周期时只提交一次并保持相位。主动发送通过 DbcComm_SendByIndex 独立入队。周期发送允许更新队列中的同类周期报文，繁忙或离线时延后重试。DBC_TX_ACCEPTED 表示下层接受了报文，硬件发送完成需要另行确认。
- RTE 工程删除 rte_comm_flush 及每信号 dirty 标志。已映射字段按需读取，未映射字段沿用项目原值。临时快照校验和编码全部成功才替换上次快照。packErrors 按报文失败次数累计。
