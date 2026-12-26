# TIME01 软件定时器与中断边界

2026-12-26，基线 `abd9e956`。本轮只修改软件定时器实现和验证，保留 1 ms 时基、回调调度、看门狗、CAN 及原厂 SDK。目标构建和实板未验。

## 执行关系与文件归属

| 入口 | 运行责任 | 本轮决定 |
|---|---|---|
| src/lib/sys/sys_cvm0146.c | MCU 初始化，按配置采复位快照、初始化软件定时器池，调用启动钩子，建立时间基准，再启用 IO、控制台和看门狗 | 保留顺序。启动钩子早于 time_init，不能依赖已运行的毫秒计数 |
| src/drivers/time_cm4.c | 校验核心时钟及屏蔽状态，配置并回读 SysTick。SysTick_Handler 调用 time_isr 后执行每滴答钩子 | 硬件计时留在驱动。原始时间取 time_now_ms，time_get 为避零截止时间 |
| src/lib/sys/sys.c | sys_update 推进前台服务；sys_mdelay 可重入前台 | 回调在前台执行，保留防重复派发逻辑。三个产品仍在产品循环中调用 sys_feed |
| src/lib/sys/sys_timer.c | 定时器池、排序、回调及调试命令 | 保留私有链表。只让诊断读快照，不为 Shell 暴露内部节点 |
| src/include/ulp/sys_irq.h | 保存并按嵌套顺序恢复 BASEPRI，阈值 0x40 | 高于屏蔽范围的 IRQ 不得读写定时器。没有将 CAN 局部 PRIMASK 替换为 BASEPRI |

参考 guiyuan-ecu 的时基归属、like_as 的前台周期入口和 zephyr_cvm0146 的早期时钟检查。继续使用现有单平台初始化及回读检查。ADC 命令文件里的 __sys_ready 在禁用代码块内；旧 EEPROM 命令的 time_get(0) 仍待设备专项评审，五个预置未选择 CONFIG_DRIVER_AT24CXX。

## 反例和修正

1. 旧版空池执行 stimer sort，在输出总数时模拟 BASEPRI 仍为 0x40。旧 list 边打印边沿哈希链取下一项，期间取消或复用会改变遍历依据。新增测试在首行输出时推进模拟时钟、取消两个定时器并重新登记。两条命令都必须保持原快照，下一次查询可见新状态。另覆盖空池、过滤和满池 32 项。
2. 先登记 40 ms 再登记 10 ms，未排序时旧查询直接读队首，返回 40 ms。现按活动截止时间求最早项，仅对选中项调用 time_left。验证重设为 5 ms、逾期 1 ms、取消、回绕附近的排序以及空池默认值。当前浅睡眠仅在剩余值为正时执行 WFI，没有证据表明实板实际多睡了 30 ms。

## 复验范围

运行 `python -m unittest scripts.tests.test_sys_runtime`。Host 使用模拟 BASEPRI、时间和输出函数，编译实际软件定时器代码。Shell 测试中 32 行共 512 字节，只有默认 EVB 启用 Shell。静态快照只供单一前台使用。恢复原屏蔽值不等于无条件打开中断。

实板需单独核对 AC6 MAP 中的静态内存变化、满池排序与查询的屏蔽时长、UART 连续打印时的主循环延迟和 CAN 丢帧计数。串口输出仍占前台时间。中断注册与 WFI 之间的唤醒竞态不在本次修正范围内。

Linux Host 按文件运行 scripts/tests/test_*.py，21 个文件、61 个用例全部通过，含五个预置的工程生成检查。Host 编译仍有已有的 __always_inline 重定义警告。未执行独立双审。
