# GPIO01 引脚查找与板级回归

基线 dbd3e65。[接口设计](../../03-框架设计/驱动层/GPIO引脚表与访问设计.md)。本轮没有修改 SDK、板级声明和输出使能时序。

## 复现与清理

旧 gpio_handle 把 16 字节名称截断后命中已有 15 字节名称，新增主机断言在旧实现失败。配置、写入和翻转曾直接解引用 GPIO_NONE，现均先拒绝。普通名字不再被解释为格式串。保留旧 gpio_get_h 对有效句柄的布尔转换，故障敏感路径用 gpio_read_checked。

AC6 使用 __gpio 段。移除 IAR/STM8 段声明、旧 Makefile 条目、禁用的 bind_search 和旧 CPU 强制启用 Shell 的条件。src/drivers/gpio/gpio.icf 原 Git blob 为 047756ce67cc057f473db37f229abae58d73a615，已用 git show dbd3e65:src/drivers/gpio/gpio.icf 核对可读取。恢复旧实现应按同一基线恢复 gpio_ulp.c、gpio.h 和 gpio/Makefile，不将旧编译器重新列为支持目标。

## 软件验证

- 15 项通过。用 python -B -m unittest 运行 scripts.tests 下的 test_gpio_outputs、test_sys_runtime、test_systick_startup、test_wdg_startup、test_rst_snapshot、test_startup_clock、test_uart2_tx、test_console_startup 和 test_platform_build.NativePlatformTest.test_native_project_and_recursive_export。GPIO 组含别名、长度边界、空句柄、极性、负错误、PCA9555 四种构建及转向灯输出。另跑 project/turn_lamp/tests/run_host_tests.py，按键及总线通过。
- 五套正式预置隔离生成、AC6 全量重建，均为 0 错误、0 警告。与 bc45115 对照，静态 RAM 均不变。正式预置只做构建，不将下表视为五套实板结果。

| 预置 | Code B | RO B | RW B | ZI B | Code 变化 B |
|---|---:|---:|---:|---:|---:|
| cvm0146 | 225404 | 13180 | 2616 | 23628 | -168 |
| turn_lamp | 89576 | 2476 | 480 | 9548 | +44 |
| evb_body_demo | 121960 | 3436 | 1080 | 10524 | +44 |
| evb_body_demo_managed | 129044 | 3484 | 1168 | 10544 | +44 |
| evb_body_demo_cold_probe | 147884 | 4860 | 1168 | 10944 | +44 |

## CVM0146 EVB 实物

两份临时镜像都基于默认 EVB，关闭 FLASH_NVM 和 NVM_CMD，版本戳来自隔离测试仓库。J-Link SWD 1000 kHz，先备份并比对 1 MiB PFlash，原数据补齐至 0x38000 字节，每次写入后校验。COM5 115200，Kvaser 通道 0 复位前已以 500 kbit/s 正常模式在线。

1. 探测版在 sys_init 后、产品正常调度前临时调用 gpio_handle("NOT_A_PIN") 得 0。配置、写、读、翻转各自返回 -1。gpio_set("LED_G", 1) 后等 2 ms，逻辑读回 1，PinsDrv_ReadPin 读 PD03 为 0。gpio_inv 后等 2 ms，逻辑读回 0，PD03 为 1。两次操作均返回 0，结束显式关闭 LED_G。只证明芯片引脚读回，不证明光输出。探测代码未进入产品。
2. 无探测代码版运行 evb_wdg_observe，13 次查询 feeds 从 1 到 13。约 12 秒收到 0x180 共 600 帧，间隔 13.460/20.023/26.730 ms，0x181 共 240 帧，47.820/50.056/50.590 ms，未见错误帧。沿用轮询串口，查询期间仍有 CON02 记录的波动。单独查询 S2/S3/S4、LED_G 均为逻辑 0。未知名称返回参数错误，随后 S2 可读、WDG 计数达到 14。未按键，不能验收消抖。
3. 恢复原镜像，完整 1 MiB verifybin 成功。复位后 9 秒收到 0x182 共 91 帧、0x183 共 180 帧，平均周期 100.130、50.063 ms，未见错误帧。
