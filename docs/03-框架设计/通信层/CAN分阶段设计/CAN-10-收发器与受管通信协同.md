# CAN-10 收发器与受管通信协同

## 请求何时能变成业务通信

例如 CAN0 的应用申请通信，ComM 记录用户位。即使产品已许可，CanSM 仍须确认当前通信周期有效、通道 AVAILABLE 且 CanIf 已开 FULL 门，Body Demo 才能使用业务数据。撤销许可或最后一个用户释放后，即使前台尚未推进下一步，也不能再从查询得到 FULL。查询本身不操作硬件，不撤回已交给硬件的帧。

| 写入者 | 持有的数据和操作 | 不能据此推断 |
|---|---|---|
| EVB 板级 | 绑定 STB 引脚，按启动顺序读取实际引脚电平 | 芯片内部工作模式 |
| CanTrcv TJA1042 | 保存最近成功请求的模式，check_stb 对照引脚，读失败或不符置 UNKNOWN | 总线无流量 |
| CanSM | 维护生命周期，查询中给出门、周期及故障隔离结果 | 控制器已经 STOPPED |
| ComM | 持有用户请求与产品许可，com_m_get_access 只读合成访问权限 | 已完成发送或收到新数据 |

查询参数或通道无效时返回 -1，不写结果。正常返回 0，先判断 FAULT_UNKNOWN 对应 FAULT，再检查周期有效性。有效期内 RX_ONLY 只供协议接收，不允许业务发送。满足首段全部条件才给 FULL，其余给 BLOCKED。调用方仍须处理 CanIf 的实时拒绝和数据超时。

## 启动与故障

普通启动在引脚复用前、控制器配置和状态读取后各检查一次 STB 高，再请求 NORMAL 并检查低。失败时走已有清理和待机恢复路径，回读失配使旧缓存失效，避免同模式请求跳过写引脚。恢复无法确认时报告 EVB_CAN_STANDBY_UNCONFIRMED。普通启动保留原状态读取条件，冷启动探针额外要求真实冷启动资格与 ERROR_ACTIVE。

受管路径故障先关门。只有已接手板级资源才尝试一次 CONTAIN。诊断时按下表解释 CanSM 快照。

| contain_attempted | standby_pad_high | 含义 |
|---|---|---|
| 0 | 0 | 未执行隔离，不能据此判断电平 |
| 1 | 0 | 已尝试，未确认待机高电平 |
| 1 | 1 | 隔离时确认 STB 高，通道仍为故障 |

## 对照依据

- [AUTOSAR CanTrcv](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANTransceiverDriver.pdf#page=34) 与 openAUTOSAR classic-platform 的 drivers/CanTrcv/CanTrcv.c。保留器件差异，TJA1042 引脚检查不推广到 TJA1043。
- [AUTOSAR CanSM](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANStateManager.pdf#page=82) 与 classic-platform 的 communication/CanSM/src/CanSM.c。autoas/as 的 infras/communication/CanSM/CanSM.c 使用控制器 STOPPED、SLEEP 操作。UFM 尚无相同的停机确认，故保留故障状态。
- [AUTOSAR ComM](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_COMManager.pdf#page=142) 与 classic-platform 的 communication/ComM/src/ComM.c 中的 CanSM_RequestComMode、autoas/as 的 infras/communication/ComM/ComM.c 中的 ComM_BusSM_GetCurrentComMode 和 ComM_BusSM_ModeIndication。借鉴请求与实际状态分离，UFM 用前台同步查询，未引入完整的异步通知、CanNm 或 SILENT 通信模式。

## 验证记录

- 主机执行 python -B -m unittest scripts.tests.test_can_trcv scripts.tests.test_sys_runtime scripts.tests.test_evb_managed_board，分批共 5 项通过。覆盖 STB 正常、读失败、错电平、缓存失效与恢复。
- python -B project/evb_body_demo/tests/run_host.py 分别无参数、带 --managed、带 --cold-probe 运行通过。检查业务许可、单路故障、隔离记录及另一通道不受影响。
- 隔离构建普通 evb_body_demo 和 evb_body_demo_cold_probe，Keil AC6 均 0 错误、0 警告。只烧录普通版一次。烧前两次备份一致，烧后 1 MiB PFlash 逐字节核对通过，保留新镜像。SHA-256 为 4bcd41eea1b722bd316bc1526cc78eaa3fda7245af85e4e289df555ce7366833。
- CVM0146 EVB 接 Kvaser CH1/CH2，CAN0/1 均 500 kbit/s。复位运行约 8 秒后两路 READY，错误事件计数均 0。基线 1.6 秒、OFF/DENY 输入 0.75 秒、停发 1.2 秒共采集 186 帧，错误帧 0。0x180、0x182、0x280、0x281、0x282 周期中位数依次为 50.06、100.10、100.10、100.10、500.55 ms。两路质量从 1 转为超时 2，拒绝许可从 DENY 转为未知。
- 本机证据位于 outputs/can10-demo-3mzzvyzo 下的 load.log、traffic.json、before.bin 和 after.bin。READY 表示通过软件启动检查，未独立测量 STB 波形。J-Link 软件复位不能证明冷启动，受管实板开门、故障隔离、Bus-Off、CAN2/3 外总线未验。后续须在真实断电重启条件下验证受管路径。
