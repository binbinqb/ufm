# CON02 UART2 发送模式对照

基线 d71379a。[发送设计与 Kconfig](../../03-框架设计/驱动层/UART2发送设计.md)。五个认可预置未改。两套启用 UART2 的预置继续使用有界轮询。

## 主机及目标编译

- 运行 `python -B -m unittest scripts.tests.test_build scripts.tests.test_uart2_tx scripts.tests.test_console_startup scripts.tests.test_sys_runtime scripts.tests.test_systick_startup scripts.tests.test_wdg_startup scripts.tests.test_rst_snapshot scripts.tests.test_startup_clock`，33 项通过。另跑 test_platform_build.NativePlatformTest.test_rst_actual_tk_saved_presets 通过。
- 模拟实际驱动的状态寄存器和中断使能。0 槽覆盖 TDRE 一直无效及随后恢复，2、5 槽覆盖最小容量、满拒绝、回绕顺序、中断排空关停和再次唤起、恢复原 PRIMASK。配置检查覆盖错误容量和旧头文件。
- 五预置 Keil AC6 隔离全量重建均 0 错误、0 警告。对照 CON01，默认 EVB Code 增 112 B，Cold Probe 增 104 B、ZI 增 4 B，另外三个产品 Code 与 RAM 不变。以下三种实板镜像均基于默认 EVB，仅在临时副本关闭 FLASH_NVM、NVM_CMD 并配置 TX 槽数。均 0 错误、0 警告，临时版本戳不用于发布。

| TX 槽数 | Code B | RO B | RW B | ZI B | 相对轮询增加 RAM |
|---|---:|---:|---:|---:|---:|
| 0 | 199012 | 12752 | 2520 | 23132 | 0 B |
| 512 | 199300 | 12752 | 2520 | 23652 | 520 B |
| 1536 | 199332 | 12752 | 2520 | 24676 | 1544 B |

## 板上方法与观察

J-Link SWD 1000 kHz，COM5 115200，Kvaser 通道 0 在复位前以 500 kbit/s 正常模式在线。每种镜像先静默 8 秒，随后两组各 8 秒，每 503 ms 发送一次 WDG 加回车。每组清空前次积压，取相邻帧的硬件时间戳差。三个镜像均收到两组各 16 次状态回复，记录中均无 CAN 错误帧。下表为每组最小至最大间隔，单位 ms。

| TX 槽数 | 0x180 静默 | 0x180 查询一 | 0x180 查询二 | 0x181 查询一 | 0x181 查询二 |
|---|---|---|---|---|---|
| 0 | 19.71～20.28 | 12.14～27.95 | 14.33～25.91 | 42.85～57.35 | 48.48～50.59 |
| 512 | 19.76～20.33 | 19.76～20.28 | 19.76～20.32 | 49.56～50.59 | 49.56～50.59 |
| 1536 | 19.76～20.33 | 19.76～20.32 | 19.76～20.32 | 49.51～50.59 | 49.51～50.59 |

每版再发一次 help，650 ms 后读取串口。轮询和 1536 槽收到 1169 字节，末尾有完整提示符。512 槽只收到 550 字节，末尾缺失。三版随后都能回答 WDG。未逐字节核对 help 全文。长输出期间没有统计 CAN 间隔。

本板短状态查询可选 512 槽。需要当前 help 长输出时优先 1536 槽。空槽、回显、换行和提示符都占容量，不能据本轮推定所有命令均不会截断。未实测持续满速发送、硬件 TDRE 故障、复位前排空、最坏关中断时间或 CPU 峰值。DMA 暂缓。

两轮实板测试均先备份并比对完整 1 MiB PFlash，镜像用原数据补齐到 0x38000 字节，写入后校验。两轮结束均恢复并通过完整 1 MiB verifybin。最终 9 秒内 0x182 共 91 帧、0x183 共 180 帧，平均间隔 100.128、50.063 ms，未见错误帧。
