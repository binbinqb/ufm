# CVM0146 转向灯验证工程

S2 切换左转，S3 切换右转，S4 切换双闪。按下稳定 20 ms 即生效。双闪时只响应 S4，再按一次关闭两灯。

详细的分层、数据流、诊断规则和改动入口见 [转向灯实现架构详解](../../docs/05-产品与示例/TurnLamp/implementation-guide.md)。

在仓库内直接打开 [turn_lamp.uvprojx](turn_lamp.uvprojx)，选择 TurnLamp，执行 Rebuild。输出在 obj/turn_lamp.hex。工程相对引用仓库的 src 和 templates，不能只搬走这个文件夹。

## 通信路径

应用只写生成的 RTE，不直接拼 CAN 帧：

```text
turn_lamp.c / hsd_sim.c
        ↓ lamp_signals_publish()
generated/rte/app_signals.c
        ↓ rte_prepare_can0_*()
generated/rte_comm.c
        ↓ tryPack 回调
generated/dbc_binding_can0.c → src/mid/dbc/dbc_comm.c
        ↓ DbcComm 周期调度
comm.c → CanIf → CAN0
```

[comm.c](comm.c) 只做 CanIf 适配和收发调度，报文 ID、周期、字节布局由 `config/turn_lamp.dbc` 经
[生成工具](../../tools/can_dbc_tools/README.md) 生成。`config/signals.json` 定义应用信号类型，`config/bindings.json`
定义信号与报文字段的映射。电压映射使用 `"raw": true`：应用直接写 uint16 毫伏值和 `0xFFFF` 无效码，不经过浮点缩放。

修改配置后重新生成：

```text
python tools/can_dbc_tools generate project/turn_lamp/config/turn_lamp.json
```

生成目录由工具覆盖，不要手改。`generated/ulp/config.h` 是产品的编译配置头，由下面的工程刷新流程写入。

## 构建与工程同步

工程使用本目录 generated/ulp/config.h，不读取原 EVB 的 build 目录。修改 [产品预设](../../configs/turn_lamp.config) 或 Makefile 选源后，在隔离副本选择 turn_lamp 配置并执行 make prj。关闭转向灯工程后，用 Python 运行 refresh_keil.py，唯一参数是隔离副本的 build 目录路径。脚本更新工程和配置头，保留个人调试设置。

## 主机测试

```text
python project/turn_lamp/tests/run_host_tests.py
```

- `test_button.c`：按键消抖、三个键的模式切换和双闪同步。
- `test_bus.c`：链接真实生成 RTE、DBC 绑定、DbcComm 和 comm.c，只替换 CanIf 与 HSD，核对两帧字节、100/50 ms 周期、BUSY 后重试取最新值、无效电压 `0xFFFF`。

已在本机验证主机测试和 Keil 全量编译（0 error，0 warning）。未验证下载、J-Link 调试和实物行为。

## CAN-09.4 接收策略

CAN0 仅发送 0x182 和 0x183。generated/can_cfg.c 调用 disable_rx 关闭接收邮箱，generated/canif_cfg.c 提供单通道和空路由。修改配置后重新生成，不能使用 filt(NULL, 0) 关闭接收。
