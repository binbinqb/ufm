# CVM0146 EVB 单槽 CAN Boot（独立工程）

**用途：** 独立 EVB 台架，用于验证本地维修许可、物理 CAN 到镜像完整性、APP 身份的链路。不是量产安全启动或远程授权升级器。Boot 单目标具备升级功能，仍受原编程准入和 S2 恢复条件限制。

## 两个独立 PRJ v3 工程

| 工程 | 目标 | 行为 |
|---|---|---|
| project/bootloader/bootloader.uvprojx | bootloader | 原 Engineering 事务及 APP 免按键交接、S2 恢复。 |
| project/app/app.uvprojx | app | 身份读取、物理 10 02；不控制负载，继承 Boot 时钟，不可独立冷启动。 |

AC6 Rebuild 自动生成各角色独立版本、SREC/BIN 和清单。PRJ 刷新只生成 Keil、SCT 与配置头，不覆盖手写 src/、board/、tests/。公共构建脚本在 tools/prj/build/。离线验证不是升级授权。SDK/reg 使用原树，不复制或打补丁。

## 地址与启动契约

| 地址（都为半开区间） | 所有者 | 规则 |
|---|---|---|
| `[0x00000,0x10000)` | Boot，64 KiB | CAN 更新不可写；启动向量在 0。 |
| `[0x10000,0xEF800)` | 单个 APP，894 KiB | APP 向量从 0x10000 起，0x10400 起保留 64 B 版本记录区，代码从 0x10440 起，打包长度为 8 字节倍数。 |
| `[0xEF800,0xF0000)` | 专用元数据，一扇区 2 KiB | 完整性校验、向量与提交标记；打包 APP 不带该区。 |
| `[0xF0000,0x100000)`、DFlash、信息区 | 不属于本工程 | 不读写更新，不做全片擦除。没有 A/B 或 Boot 自升级。 |

```text
上电 / 手动复位
  Boot Reset_Handler：ECC RAM、向量、120 MHz 时钟、C 环境
  ├─ 工程 Boot 收到有效软件复位交接：进入编程会话并回 50 02
  ├─ S2 有效（PA12 低）：保留恢复路径；不必先访问可能损坏的 APP
  ├─ Flash 未完成装载、有装载错误或忙：不读 APP、不授予写权限
  └─ 无 S2 且 Flash 可用：读提交标记 -> 核对边界、向量、整个镜像 CRC
        ├─ 不通过：Boot 保持 CAN 诊断（未按 S2 不可写）
        └─ 通过：在启用 Boot CAN、SysTick、WDG 之前交接
                 -> 屏蔽 IRQ、停止 SysTick、清 NVIC/PendSV/pending
                 -> VTOR=0x10000，设置 MSP，跳入 APP Thumb Reset_Handler
                 -> APP 自己重建 SRAM / C 环境，不重复配置在用 PLL
```

APP 的初始 MSP 必须等于本产品链接约定 `0x2000F000`，Reset 向量低位为 1，真实入口须在已验证镜像的代码区。提交完成后以 11 01 复位，重新校验 APP。由于采用单槽，升级中途掉电可能失去旧 APP；没有自动回滚。**CRC 用于检测意外损坏，不验证来源或签发者。** S2 仅为孤立台架的物理使能，不能替代量产鉴权。

## 已定型的升级时序

~~~text
APP 10 02 -> 7F 10 78 (wait for TX confirm) -> automatic reset
Boot 50 02 -> 34 (erase) -> 36 (256 B) -> 37 (validate and commit)
           -> 11 01 / 51 01 -> reset -> new APP
~~~

S2 只用于救援，不是正常升级步骤。保持 Boot 关闭 Cache 和 PFlash 预取、APP 初始化后恢复、严格 ECC 检查、256 B 编程和异步日志行为。本次只迁移工程组织，不修改上述逻辑、授权状态或协议。

## 公共协议与独立升级事务

APP 与 Boot 共用 UFM UDS / ISO-TP 栈，角色由各自静态服务表限定，单一前台所有者，不复制协议栈。APP 默认只注册 22；确认已安装 Boot 版本和交接资格后再注册 10 02。Boot 仅注册 10/11/22/34/36/37，仍使用原 EVB 准入规则和镜像事务，不开放新的 SID、地址或量产鉴权。未注册 3E/27/31。

~~~text
APP:  CAN0 -> evb_link_poll_rx -> server.isotp -> Uds_Run
           -> app_diag -> shared 10/22 -> confirmed 78 -> handoff + reset
Boot: CAN0 -> evb_link_poll_rx -> server.isotp -> Uds_Run
           -> boot_diag -> shared typed 10/11/22/34/36/37
           -> boot_protocol -> boot_image -> boot_target
~~~

UDS 请求缓存为 258 B，响应配置为 8 B；U4 单作业保留原请求，不另复制 256 B 数据。Boot 中 34/36/37 必须确认对应的 78 后才推进介质一步；11 01 只有提交并验证有效后才返回 51 01，实际 TX 确认后复位。启动 APP 交接后的 50 02 在 CAN ingress 前由共享编码器提交（不是伪造接收请求）。Boot 保持原无 S3 超时的产品状态机；P2/P2* 与总作业上限依据可见时钟，原 1 s 或 4 擦除/32 校验步的续 78 兜底保留，不能当物理壁钟保证。

Boot 与 APP 通过 0x1FFF03F8 的两个互补字传递一次性请求；APP 仅在 78 确认后写入。断链时先撤销 Boot 本次启动的写入许可，再清旧 RX、取消作业；已提交介质状态不回滚、不自动重做。旧 U5 raw dispatcher 完整保存在 tests/legacy_protocol/，旧只读 Boot 角色在 tests/legacy_readonly/；仅 Host 回归使用，编译放行明确拒绝旧 dispatcher 或占位写服务进入生产 Boot。

## 谁做什么

- `evb_link.c`：不再私有持有 ISO-TP 对象，只构造配置和处理帧入口；沿用 EVB 的 CAN0（500 kbit/s）和 TJA1042 启动，硬件精确过滤 0x7E0，前台再排除扩展、远程及功能寻址。ISO-TP RX 块大小为 1；所有本端回复只用一个 TX 邮箱，不能让稍晚就绪的最终应答越过 pending。入邮箱不等于已被对端 ACK。
- `bootloader/main.c`：启动准入、维护通信和看门狗。Boot 活动作业期间丢弃原始 RX，不向 ISO-TP 投递新 FF；失联先 revoke 后 Abort。
- `bootloader/diag/boot_diag.c`：静态角色表、实际 UDS 单作业、共享服务编解码及排期。34/36/37 对应 78 必须确认 TX0 才能启动介质操作；每 1 s 或 4 擦除/32 校验步续 78。**擦除/写入/校验结果未知时不重放介质命令。**
- `bootloader/upgrade/boot_protocol.c` / `bootloader/upgrade/boot_image.c`：升级事务、地址边界与最终提交顺序独立于 CAN 和目标芯片；见[单槽协议与提交格式](BOOT-V1.md)。F189 区分 Boot/APP；F1A0 的写门是“本构建、本硬件状态、本次复位都允许”，不是单指按键。S2 强制恢复时不访问旧镜像，valid=0 表示**没有已验证的旧 APP**，不等于已经证明旧镜像损坏。
- `board/boot_target.c`：所有底层访问仍受 APP 或元数据边界约束，其他区域即便上层参数错误也拒绝。擦除后走原厂扇区判空；编程前验证普通 FlexRAM 模式并对整个 256 B Section 判空。Boot 读取时按 8 B Phrase 做物理判空，只有空白才合成 FF。非空先预检，再做 AHB 读、ECC 检查和 FTFC 比较；不把缓存命中值当作独立介质证明。遇失败不自动重做。
- `link/bootloader.sct`：复用现有启动所需的区域名，约束 load image 总长度。Boot 把原厂 Flash 驱动的有效代码以及忙时不可屏蔽异常停机函数放入 SRAM。命令期间仅修改 SRAM 向量表中的 NMI/HardFault，屏蔽普通中断，返回后恢复。若忙时发生上述异常则留在 SRAM 停机，不假定可以安全继续。原厂 CCIF 等待不被擅自改成软件超时。
- `tools/prj/build/check_targets.py`：解析 HEX 校验和、绝对地址、向量及链接 MAP，逐条检查忙时 SRAM 指令中的分支目标；检查 APP 不含编程路径，并输出可用于 Python 工具的 `app.bin`（0xFF 补空洞并对齐 phrase）。

## 验证与放行边界

Keil 各自 Rebuild，在仓库根执行：

~~~powershell
py -3.12 -B tools/prj/build/check_pair.py project/bootloader/build/artifact project/app/build/artifact
py -3.12 -B -m unittest discover -s project/bootloader/tests
gcc -std=c99 -Wall -Wextra -Werror project/bootloader/tests/test_boot_timing.c -o <临时目录>/test_timing.exe
~~~

历史只读角色回归继续执行 Host 测试、真实 ISO-TP/公共 UDS 及旧只读服务表；不连接 CAN 硬件。

Host 的 447 个扇区/屏蔽 SysTick 用例、只读 UDS 角色及邮箱失败用例、链接后的同槽检查均不是实板试验。实板清单应先完成：Boot/APP 的身份与 S2 边界；独立核对芯片料号、供电、Flash 分区/保护和可丢弃内容；再单独评估是否允许工程版写入。写入期间的同 bank 执行、异常行为、扇区擦写/WDG/P2 最坏时序、缓存/预取及真实 ECC 读回一致性、通信中断/复位后不跳半成品，均需物理证据。读到 AHB ECC 异常时拒绝资格；**若损坏读直接触发 CPU 故障，无 S2 时不承诺自动恢复到可通信 Boot**，应断电或复位并按住 S2 走不读取 APP 的恢复入口。无生产级签名、身份授权、抗重放、防回滚或自动恢复旧版本的交付承诺。

本原型不提供远程下载 RAM 驱动、不调用全片/整块擦除、不涉及第三方设备。单目标仍是台架工程，不得当作量产发布。

## M1～M3 介质与启动交接

Boot 在 APP 校验前关闭 Cache 与 PFlash 预取，直到移交。APP 继承时钟，在 Mcu_Init 后恢复这两项。双方检查使能位，配置错误时 Boot 不开放写入或移交，APP 不启动业务通信。不要把 Cache 控制寄存器的写值与稳定读值直接比较。Boot 的 Read1s、CheckPhrase 和擦写函数需通过 RAM 链接检查。

PRJ v3 工程：板级入口 board/board_bsp.c/h，业务目录 bootloader/，SCT 位于 link/，原始构建输出 build/obj/，后处理及验证报告 build/artifact/。

板级 GPIO/CAN0 配置与诊断传输均归本工程 board/ 手写维护；PRJ v4 刷新不会覆盖。
