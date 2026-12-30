# CVM0146 独立 RAM Flash Driver · 实验版 ABI 1

[driver.h](driver.h) 是接口定义。使用 AC6 单独链接 [driver.c](driver.c) 和仓库原厂 flash_drv.c，不修改 SDK 或产品工程，不依赖已编译 Boot 对象。仅适用于独占运行环境，尚无设备端装载方。

从 tools/can_bootloader 运行，输出到独立目录。仿真依赖 Unicorn 2.1.4，只在单独的开发环境安装。

~~~powershell
python flash_driver/build.py --out T:/ulp/u8-evb/driver
python flash_driver/emulate.py T:/ulp/u8-evb/driver
~~~

生成 driver.axf、driver.map、driver.dis、driver.bin、driver.srec、driver.json。AC6 目录由 --ac6 指定。链接起点 0x20008000，最多 8192 B，Thumb 入口 0x20008001。调用约定为 AAPCS 32 位整数参数，R0 操作、R1 绝对地址、R2 缓冲指针，R0 返回结果。查询 ABI 为 0x46440100。无 C 启动过程。写入或比较使用调用者独占的 0x2000A000 起始 256 B。擦除按 2048 B，编程按 256 B。目标限于 [0x10000, 0xEF800)，不写 Boot、元数据、DFlash 或保留区。

调用方须为代码、数据和栈实际保留空间，完成 RAM ECC 初始化，关闭 Cache 和预取，维持 ECC 检查及普通 FlexRAM 模式；屏蔽可屏蔽中断，VTOR 位于 0x1FFF0400，保证 NMI/HardFault 处理函数及其依赖均在 RAM、命令期间不取指 Flash。驱动检查基本条件和错误位，不能证明处理程序依赖、装载授权或 RAM 使用权。SDK 在 CCIF 未返回时持续等待，尚无实板超时恢复证明。编程后逐短语使用控制器比较，整包 CRC 和元数据由未来装载方负责。

以上地址仅用于独立链接和仿真，没有在当前产品中划定。不可将该 SREC 当作 APP，也不可将其写入运行中的 ECU。实现实际外部 Driver 需另行设计 Boot 的 RAM 保留、传输、完整性校验、授权、异常处理和调用流程，并重新验证。当前冻结版 34 只接受 APP 起始地址。
