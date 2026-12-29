# CVM0146 EVB 单槽 CAN Boot（独立工程）

**用途：** 在独立 EVB 上验证一条从本地维修许可、物理 CAN 到镜像完整性和 APP 身份的链路。不是量产安全启动、远程授权升级器或车上放行结论。默认工程可以构建、读取诊断状态和启动已提交的有效 APP，**不能擦写**。工程写入候选不是日常发布物，尚不建议在任何含需保留数据的板上使用。

## 两个工程，三种构建

| 打开的工程 | 目标 | 行为 |
|---|---|---|
| `project/bootloader/bootloader.uvprojx` | **Boot read-only**（默认） | 可读 F189/F1A0；写入入口关闭，最终 AXF 中没有可调用的擦扇区/写 phrase 命令。 |
| 同一 Boot 工程 | **Engineering only - PFlash** | 唯一编译写适配的台架候选。即使选中该目标，也必须有本次复位采样到的 S2 和健康的 Flash 装载状态。 |
| `project/app/app.uvprojx` | **APP via Boot** | 应用只提供身份读取，不控制负载；继承本 Boot 的时钟。单独链接和生成 HEX，不是从物理地址零独立冷启动的镜像。 |

Keil/Arm Compiler 6；打开指定工程编译即可。不依赖其他三个正式产品，不运行配置工具、不改工作区活动配置。项目文件已经提交在各自目录；调整清单或工具链时运行 `python project/bootloader/make_projects.py` 重新生成。SDK/reg 文件以原树源文件参与构建，没有复制、覆盖或补丁；只读参考原厂示例的“独立链接、诊断传输与 Flash 作业分开、完成后重新启动”思路，不承诺与其专用上位机、地址或内部协议兼容。

## 地址与启动契约

| 地址（都为半开区间） | 所有者 | 规则 |
|---|---|---|
| `[0x00000,0x10000)` | Boot，64 KiB | CAN 更新不可写；启动向量在 0。 |
| `[0x10000,0xEF800)` | 单个 APP，894 KiB | APP 向量从 0x10000 起，代码从 0x10400 起，打包长度为 8 字节倍数。 |
| `[0xEF800,0xF0000)` | 专用元数据，一扇区 2 KiB | 完整性校验、向量与提交标记；打包 APP 不带该区。 |
| `[0xF0000,0x100000)`、DFlash、信息区 | 不属于本工程 | 不读写更新，不做全片擦除。没有 A/B 或 Boot 自升级。 |

```text
上电 / 手动复位
  Boot Reset_Handler：ECC RAM、向量、120 MHz 时钟、C 环境
  ├─ S2 有效（PA12 低）：保留恢复路径；不必先访问可能损坏的 APP
  ├─ Flash 未完成装载、有装载错误或忙：不读 APP、不授予写权限
  └─ 无 S2 且 Flash 可用：读提交标记 -> 核对边界、向量、整个镜像 CRC
        ├─ 不通过：Boot 保持 CAN 诊断（未按 S2 不可写）
        └─ 通过：在启用 Boot CAN、SysTick、WDG 之前交接
                 -> 屏蔽 IRQ、停止 SysTick、清 NVIC/PendSV/pending
                 -> VTOR=0x10000，设置 MSP，跳入 APP Thumb Reset_Handler
                 -> APP 自己重建 SRAM / C 环境，不重复配置在用 PLL
```

APP 的初始 MSP 必须等于本产品链接约定 `0x2000F000`，Reset 向量低位为 1，真实入口须在已验证镜像的代码区。升级成功不立即跳转，不支持 UDS 0x11，须松开 S2 并手动复位。由于采用单槽，升级中途掉电可能失去旧 APP；没有自动回滚。**CRC 用于检测意外损坏，不验证来源或签发者。** S2 仅为孤立台架的物理使能，不能替代量产鉴权。

## UDS 共用实现（第一阶段）

原厂示例的 APP 和 Boot 都实例化 UDS 与 ISO-TP。两份 ISO-TP 源/头和 UDS stack 实现内容一致，角色差别主要落在配置、服务及产品任务；不是要求 UFM 再复制协议栈。参见平台设计指南 §2.2、§2.3 和原厂两工程源码组织。

本阶段默认 Boot 与 APP 共享 `src/mid/uds/stack/uds.c`、`uds_service22.c`、`src/mid/isotp/isotp.c`，每个镜像有一个 UDS 实例（内嵌唯一 ISO-TP 实例）、独立角色 DID 表：

| 角色 | 服务表 | DID | 未登记服务 |
|---|---|---|---|
| APP | 0x22（仅单 DID） | F189 | NRC 0x11 |
| 默认只读 Boot | 0x22（仅单 DID） | F189、F1A0 | NRC 0x22 |

两个新只读目标以相同编译宏将 UDS 请求容量固定为原 EVB 的 258 字节、应答容量 8 字节；其他工程保持公共 UDS 默认值，不跨目标混链接结构布局不同的对象。

两个角色都拒绝恶意/误发的 0x10、0x34、0x36、0x37；不登记占位写服务。读回不改变会话/写许可。没有新的编程授权、签名、远程复位或下载能力。F189、F1A0 长度、数据、非法 DID 与非法长度保持旧工具合同。

```text
CAN0 物理帧 -> evb_link_poll_rx -> server.isotp
  -> Uds_Run -> 共用只读服务22 -> app_diag/boot_diag 的静态 DID 数据
  -> 共用 ISO-TP -> CAN0 TX0
```

正常只读发送时，只有驱动明确告知邮箱 BUSY、未接受的回复可由公共 UDS 保留；同一毫秒内不反复发，50 ms P2 到期放弃旧回复，观察到 Bus-Off 代际变化/失效时丢弃旧事务。通用发送错误不盲重试。入邮箱不代表实际送达。

工程写候选仍沿用上轮独立 `boot_protocol.c` 与原先事务逻辑（同一 ISO-TP），不链接共同 UDS dispatch。其共同化属于下一阶段，需另行审查 Flash、异步事务、时序与权限，不因引入公共栈放宽物理门；仍未批准上板写入。

## 谁做什么

- `evb_link.c`：不再私有持有 ISO-TP 对象，只构造配置和处理帧入口；沿用 EVB 的 CAN0（500 kbit/s）和 TJA1042 启动，硬件精确过滤 0x7E0，前台再排除扩展、远程及功能寻址。ISO-TP RX 块大小为 1；所有本端回复只用一个 TX 邮箱，不能让稍晚就绪的最终应答越过 pending。入邮箱不等于已被对端 ACK。
- `boot_entry.c`：先做准入，再启动维护通信与看门狗。默认目标运行公共 UDS。工程候选在事务仍在擦除/验证时继续发对应 SID 的 NRC 0x78。P2*=5 s 是诊断等待窗口，不是物理指令超时。每接近 1 s、或每 4 个擦除步/32 个校验步，即安排单个 pending；即使屏蔽中断期间 SysTick 丢计数，也有工作进展触发。0x36 在执行同步的最多 32 次 phrase 编程前先提交一次 pending；若硬件单次命令本身卡死，前台不能续包，**禁止把上位机超时解释为可以重试写入**。
- `boot_protocol.c`（仅工程候选）/ `boot_image.c`：升级事务、地址边界与最终提交顺序独立于 CAN 和目标芯片；见[单槽协议与提交格式](BOOT-V1.md)。F189 区分 Boot/APP；F1A0 的写门是“本构建、本硬件状态、本次复位都允许”，不是单指按键。S2 强制恢复时不访问旧镜像，valid=0 表示**没有已验证的旧 APP**，不等于已经证明旧镜像损坏。
- `boot_target.c`：所有底层访问仍受 APP 或元数据边界约束，其他区域即便上层参数错误也拒绝。擦除后走原厂扇区判空；写入时使用硬件 ECC 的 8 字节 phrase 并通过 FTFC 对比。工程模式下，CPU 所取的数据再与同地址的 FTFC 校验比较；不把缓存命中值当作独立介质证明。遇失败不自动重做。
- `evb_slot.sct`：复用现有启动所需的区域名，约束 load image 总长度。工程目标把原厂 Flash 驱动的有效代码以及忙时不可屏蔽异常停机函数放入 SRAM。命令期间仅修改 SRAM 向量表中的 NMI/HardFault，屏蔽普通中断，返回后恢复。若忙时发生上述异常则留在 SRAM 停机，不假定可以安全继续。原厂 CCIF 等待不被擅自改成软件超时。
- `check_targets.py`：解析 HEX 校验和、绝对地址、向量及链接 MAP，逐条检查忙时 SRAM 指令中的分支目标；检查默认 Boot 不含破坏性 API，并输出可用于 Python 工具的 `app.bin`（0xFF 补空洞并对齐 phrase）。

## 验证与放行边界

```powershell
# 先在 Keil 编译上述三个目标，再在仓库根执行：
python project/bootloader/check_targets.py --fromelf <fromelf.exe路径> --out <本地临时产物目录>
gcc -std=c99 -Wall -Wextra -Werror project/bootloader/tests/test_boot_timing.c -o <临时目录>/test_timing.exe
```

只读角色回归使用真实 ISO-TP、公共 UDS 与两个产品 DID 表，模拟 CAN 邮箱，不连接 CAN 硬件。在仓库根执行：

```powershell
gcc -std=c99 -Wall -Wextra -Werror -DUDS_MAX_PAYLOAD_SIZE=258 -DUDS_RSP_LEN_MAX=8 `
  -Iproject/app -Iproject/bootloader -Isrc/mid/isotp -Isrc/mid/uds/stack -Isrc/mid/uds/user `
  project/bootloader/tests/test_evb_diag.c project/app/app_diag.c `
  project/bootloader/boot_diag.c project/bootloader/evb_diag.c `
  src/mid/uds/stack/uds.c src/mid/uds/user/uds_service22.c src/mid/isotp/isotp.c `
  -o <临时目录>/test_evb_diag.exe
```

Host 的 447 个扇区/屏蔽 SysTick 用例、只读 UDS 角色及邮箱失败用例、链接后的同槽检查均不是实板试验。实板清单应先完成：只读 Boot/APP 的身份与 S2 边界；独立核对芯片料号、供电、Flash 分区/保护和可丢弃内容；再单独评估是否允许工程版写入。写入期间的同 bank 执行、异常行为、扇区擦写/WDG/P2 最坏时序、缓存/预取及真实 ECC 读回一致性、通信中断/复位后不跳半成品，均需物理证据。读到 AHB ECC 异常时拒绝资格；**若损坏读直接触发 CPU 故障，无 S2 时不承诺自动恢复到可通信 Boot**，应断电或复位并按住 S2 走不读取 APP 的恢复入口。无生产级签名、身份授权、抗重放、防回滚或自动恢复旧版本的交付承诺。

本原型不提供远程下载 RAM 驱动、不调用全片/整块擦除、不涉及第三方设备。日常使用禁止将工程写目标当成默认固件发布。
