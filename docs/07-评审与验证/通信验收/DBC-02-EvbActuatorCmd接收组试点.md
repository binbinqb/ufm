# DBC-02　EvbActuatorCmd 接收组试点

2026-12-29 · CVM0146 EVB · R2 实施与实测记录

## 1. APP 怎么取数

负载控制每轮只取一次 CAN0 命令。调用者持有局部变量，读取成功后可以在本轮反复使用。不要在后续周期沿用上一次成功结果。

~~~c
app_actuator_cmd_t cmd;

if (!app_signal_read_actuator_cmd(&cmd, NULL))
    return false;
if (cmd.outputs_enabled != APP_OUTPUTS_ENABLED_ON)
    return false;

return tester_has_authority();
~~~

以上是远程许可判断的示意。实际 evb_load_requests.c 中由 load_requests_run 持有 cmd，向 remote_loads_enabled 传入地址。即使远程无许可仍然执行 bcm_lamp_step，保留 S2 本地路径。

| 数据 | 写入和使用 |
|---|---|
| CAN0 标准帧 0x100，8 字节 | DbcComm 沿用原有接收与超时处理。RTE 适配器发布三路请求、总使能、计数、闪烁周期和亮灯时间。CmdChecksum 与 ControlMode 不进入组，未新增 E2E 校验 |
| rx_can0_evb_actuator_cmd | 沿用一份 valid、generation、updated_ms。未收、失效或禁用时返回 false，保留调用者快照，选填状态仍更新。out 为空则两者均不写 |
| CAN1 标准帧 0x251 | 单独读取测试端授权。命令超时 200 ms，授权超时 600 ms，两者互不续期 |
| APP | 仅使用有效组。ON 常亮，BLINK 按同一相位判断，其余关闭本路。周期不足 2 ms 或亮灯时间不小于周期时不闪烁 |

前台按接收处理、控制计算、发送处理的顺序执行。组读取只复制已发布字段，不添加常驻镜像、队列或锁。中断不得直接写 RTE。以后若改为并发发布，须先提供一致性保护。保留单信号接口及其原有失效读值行为。

## 2. 配置与生成

- 产品在 src/tasks/cvm0146_evb/config/cvm0146_evb_signals.json 声明 groups.actuator_cmd。枚举共享只约束类型，不能据此合并不同报文。
- tools/can_dbc_tools/can_dbc 下 mapping.py 读取组，rte.py 在完成绑定后按通道和报文对应的状态成员校验，generator.py 传给模板，editor.py 在保存和另存时保留组。拒绝重名、重复或缺失成员、混入本地或发送量、跨帧和跨通道。
- templates 下 rte_types.h.j2、rte.h.j2、rte.c.j2 分别生成 generated/rte 下 rte_types.h、app_signals.h、app_signals.c。无组工程无需修改。原生编解码器和 RTE 存储布局未改。
- 主机回归在 tools/can_dbc_tools/tests/test_tool.py，工具用法见 [工具说明](../../../tools/can_dbc_tools/README.md)。

## 3. 验证证据

主机 65 项测试全部通过，执行 python -B -m unittest discover -s tools/can_dbc_tools/tests。组测试覆盖空指针、失效保留、状态来源、错误 ID、199/200 ms 边界、接近计时回绕的时间戳、禁用再启用、重新初始化、配置拒绝及另存。三路四种请求共 64 种组合，各检查亮灭两个相位。原有矩阵替换和 S2 用例继续运行。EVB、Body Demo、TurnLamp 分别执行 check 均一致。

隔离副本从 cvm0146.config 关闭 DRIVER_FLASH、FLASH_NVM、NVM_CMD、EVB_EEPROM_CMD 和 UDS。Keil AC6 V6.24 重建零错误零警告。Code 192740、RO 12160、RW 2480、ZI 13048 字节。链接报告给出组函数代码 152 字节、自身栈 16 字节，load_requests_run 最大调用链 92 字节。未测整机栈峰值。

J-Link 两次读取 1 MiB 程序区一致且与 CAN-14 留板镜像相符。保留 HEX 未覆盖字节，烧录一次后全区回读一致。Kvaser 两通道均为 500 kbit/s。记录 803 帧，其中 CAN0 的 0x180 共 247 帧，未记录错误帧。下表取首字节低六位，每两位一路，最低两位对应负载 0。

| 输入 | 0x180 实测 |
|---|---|
| 启动、仅有命令无授权 | 均为 0x00 |
| 授权有效，命令首字节 0x49，周期 500 ms，亮 250 ms | 0x01 与 0x05 交替 |
| 首字节 0x47，0 路 INVALID，1 路 ON | 稳定为 0x04 |
| 保持授权，停止命令 | 0x04 回到 0x00 |
| 首字节 0x15，总使能关闭 | 0x00 |
| 持续发送 0x55，停止授权 | 0x15 回到 0x00 |
| 收尾发送关闭命令 | 0x00 |

0x180 来源为 evb_io.c 的 GPIO 写入结果与回读。未独立测量引脚波形或功率负载，未在板上注入故障或测定精确超时边沿。未做 Bus-Off、带存储配置或跨任务并发验证。保留本次 EVB 测试镜像。

## 附录　依据与复查

[AUTOSAR COM R22-11 §7.4.1，SWS_Com_00051](https://www.autosar.org/fileadmin/standards/R22-11/CP/AUTOSAR_SWS_COM.pdf#page=59) 要求一致地复制信号组。对照本地 classic-platform-master/communication/Com/src/Com_Com.c 的 Com_ReceiveSignalGroup（临界区内复制到影子缓冲）和 as-master/infras/communication/Com/Com.c 的同名函数（按组复制）。UFM 采用前台串行约束和调用者快照，未实现完整 AUTOSAR COM。

本机证据在 outputs/dbc02-evb7，包括 final.log、build.log、board.py、result.log、traffic.json、before.bin、after.bin。留板全区 SHA-256 为 d88a30de7f523cd85b3a21a54b86c5bf76037b2992f77b89d661957ebf76d62d。
