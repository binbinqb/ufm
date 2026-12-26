# WDG01 前台喂狗与通信并行观察

2026-12-26，基线 3de4c96。本批只增加测试和记录。复用 TIME05 已编译的 EVB 隔离镜像，未重新构建五套目标。该镜像关闭 FLASH_NVM、NVM_CMD，SHA256 为 c76b5d0713809d5feca9f010e4c0bd716f0cbe42982be9be070b50f8260bc378。

## 调用链与共享数据

- 三个产品各自从前台调用 sys_feed。sys_cvm0146.c 转到 wdg_service。五个预置均设 4000 ms，内部看门狗到期才写刷新键，下一次按实际写入时刻加 1000 ms。外部服务钩子每次调用，不能合并两个周期。wdg_init 确认失败时不调用 __sys_ready。未修改喂狗策略。
- CVM0146 UART2 中断写入 rx 后发布 head，前台读出后推进 tail。队列留一个空槽，满时新字节丢弃。五预置均未开启 CONFIG_CONSOLE_FIFO，不能用 console_fifo.c 的 BASEPRI 保护来解释 UART2。当前连续查询没丢应答，不代表满队列或溢出恢复已验收。
- CAN0 错误回调切换与清除错误路径使用局部 PRIMASK 并恢复原值。UART2 和 CAN0 邮箱优先级见 [TIME05](TIME05-定时器快照与实板回归.md)。本轮未发现这两个驱动直接从中断调用 sys_alarm。未测最坏关中断时间。

## 主机

运行 `python -B -m unittest scripts.tests.test_wdg_startup scripts.tests.test_sys_runtime scripts.tests.test_systick_startup`，8 项通过。WDG 桩按 32 位毫秒回绕，模拟零截止值映射为 1。新增 wrap 场景在 tick 0 不写、1 写入。迟到至 2501 时只写一次，同一时刻重复调用和 3500 均不写，3501 才再次写入。六次服务均传到外部钩子。停喂命令仅在主机模拟。

## 实板

1. 独占设备，打开 Kvaser 物理通道 0，正常模式 500 kbit/s，串口 COM5 115200。J-Link SWD 1000 kHz 对照原备份核验起始 1 MiB。使用原数据补齐镜像尾部，写入地址 0 起 0x38000 字节并校验。复位启动，约 1.1 秒时暂停读取寄存器并继续，采样在恢复运行后进行。
2. 自动化入口调用 [evb_wdg_observe.py](../../../scripts/tests/evb_wdg_observe.py) 的 observe(port, bus)。串口必须在启动前打开。独立运行可用 `python -B scripts/tests/evb_wdg_observe.py --port COM5 --channel 0`，由外部台架在前 5 秒内启动已烧录的 EVB。脚本只做状态查询与监听，要求新启动横幅及空闲提示符，不负责烧写、复位、恢复。依赖 pyserial 和 python-can。
3. 每秒只读查询 WDG，约 12 秒共 13 次。均返回 enabled=1、timeout_ms=4000、inhibited=0。feeds 从 1 逐次升至 13，count 采样范围 25 至 36。feeds 统计软件刷新写入，不能推断硬件实际超时精度。
4. 无 CAN 错误帧。标准数据帧 0x180 共 599 帧，最小/平均/最大间隔 19.560/20.026/20.580 ms。0x181 共 239 帧，49.560/50.065/50.590 ms。短时观察未设置产品时限判据。
5. 最终恢复原固件，J-Link verifybin 完整 1 MiB 成功。复位运行后约 5 秒采到 0x182 共 51 帧、0x183 共 100 帧，平均间隔各为 100.130、50.063 ms，未见错误帧。

尚未进行实板停喂、超时复位与复位来源确认，未注入故障或执行 NVM 写入。无控制台时的启动异常、UART2 满队列与临界区时长继续单列。
