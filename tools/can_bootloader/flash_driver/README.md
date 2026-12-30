# CVM0146 RAM Flash Driver ABI 2

独立 Driver 的边界见 [driver.h](driver.h)。用 AC6 编译 Driver 和仓库原厂 `flash_drv.c`，不修改 SDK/reg，不链接 Boot 镜像，也不访问实板。

## 构建和绑定

在 `tools/can_bootloader` 下执行：

~~~powershell
python flash_driver/build.py --out T:/ulp/ufm-fd1-driver-20261230
python flash_driver/emulate.py T:/ulp/ufm-fd1-driver-20261230
~~~

`--ac6` 可指定编译器目录。仿真需要 Unicorn 2.1.4，仅用于开发。固定编译器及源码下，`driver.bin`、`driver.srec`、`driver.json`、`flash_driver_trusted.h` 可重复生成。AXF、MAP、反汇编用于审查，不作为升级文件。构建检查 AXF 只有一个固定地址 RX 加载段，没有额外加载或清零区域，BIN 与加载段逐字节一致。

Boot 在构建时纳入同批 `flash_driver_trusted.h`，固定 ABI、地址、字节数和 SHA-256。上位机资源使用同批 SREC 和 JSON，不接受用户选择任意 Driver。JSON 中 `sha256` 与 `crc32` 均按原始连续 BIN 字节计算；CRC32 使用 ISO-HDLC，JSON 值为无符号整数。CRC 用于传输校验，不能替代 Boot 内的 SHA-256 固定比对。`execution_authorized` 保持 false：构建工具不决定设备运行授权。

## 接口和地址权限

入口 0x20008001（Thumb，AAPCS 软件浮点），装载区 `[0x20008000, 0x2000A000)`。R0 为操作、R1 为字节地址、R2 为固定 256 B staging 指针 0x2000A000（擦除传 NULL），R0 返回操作状态。仅在 Boot 完成信任校验后调用 QUERY。

| 操作 | 编号 | 允许目标 | 完成判据 |
|---|---:|---|---|
| QUERY | 0 | 不访问 Flash | 返回 0x46440200 |
| ERASE | 1 | APP 内对齐的 2048 B 扇区，或 0xEF800 commit 扇区 | 擦除完成并控制器判空 |
| PROGRAM | 2 | APP 内对齐的 256 B 段，或 0xEF800 首段 | 判空、写入并逐 8 B 校验 |
| VERIFY | 3 | 同 PROGRAM | 逐 8 B 控制器比对 |

APP 有效区为 `[0x10000, 0xEF800)`。commit 只允许首 16 B 有数据，PROGRAM 和 VERIFY 均要求 staging 的第 16～255 字节全为 FF。禁止访问 Boot、其他 commit 段、PFlash 尾部及 DFlash。Boot 仍拥有镜像有效标识和操作顺序。

调用者独占代码与 staging RAM，完成 ECC 初始化，关闭 Cache/预取并保留 ECC 检查。调用期间全局中断屏蔽、VTOR 位于 0x1FFF0400、NMI/HardFault 处理闭包位于 SRAM；栈也必须位于不重叠的 SRAM。Driver 不初始化系统、不更改授权或向量，且 FTFC 未完成时不返回。操作失败可能已改变介质；禁止盲目重试。独立仿真不证明 Boot 实际装载、芯片真实擦写时序或断电行为。
