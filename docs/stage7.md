# 第七阶段 · CVM0146 EVB 资源与交付审查

本轮只改构建、导出和校验工具。固件源码未改，两个配置的链接分项与第六批相同。板上验证见[统一联调记录](board-test-2026-12-21.md)。

## 固件占用

Keil ARMClang 6.24 全量构建，单位为字节。对照组同时关闭 DEBUG 和 LIB_SHELL，差值包含两者影响。

| 指标 | 调试版 | 关闭调试和 Shell |
| --- | ---: | ---: |
| Code | 214852 | 182352 |
| RO | 13204 | 5808 |
| RW | 2584 | 2492 |
| ZI | 22688 | 21168 |
| Code + RO + RW | 230640 | 190652 |
| MAP 压缩后 Total ROM | 228396 | 188424 |
| HEX 数据记录合计 | 228400 | 188424 |
| 静态 RAM，RW + ZI | 25272 | 23660 |

关闭调试和 Shell 后，MAP 报告的 ROM 减少 39972 字节，静态 RAM 减少 1612 字节。HEX 包含对齐填充。链接区大小不能直接当作可用 Flash，仍须核对产品分区。

两版 ZI 均已包含栈 2048 和堆 4096。调用图中最长已知链为 1344 字节，从 can0_init 进入 FlexCAN 增强 FIFO 过滤器初始化。当前配置关闭增强 FIFO，静态工具仍会计入这条路径。递归环、间接调用和中断叠加未完全覆盖，不能把相减得到的 704 字节当作安全余量。保留当前栈和堆。

## 哪些内存值得继续看

- uds 占 4280，recv_buf 占 4096，send_buf 占 512。先测长报文接收、诊断处理和应答期间的数据生命周期，避免复用缓冲区时覆盖尚未发送的数据。
- ports 占 1968，关闭调试后占 1960。两路各有 932 字节数组，计算为 33 × 16 + 33 × 4 + 16 × 16 + 16。另两路未分配 CanIf 队列。没有队列峰值证据前不缩容。
- 四路驱动 cfgs 每路 340。sys_timer_list 占 1024，rte_store 占 656。调试命令 crc_cmd 的 bench.buf 占 1025，关闭后消失。

## 历史内容清查

按相对路径逐文件比较字节。仅旧侧有指新侧同一路径下找不到文件，迁移或重命名仍有可能。

| 旧目录或归档 | 对照 | 总数 | 相同 | 不同 | 仅旧侧有 |
| --- | --- | ---: | ---: | ---: | ---: |
| templates/src | src | 2436 | 2376 | 59 | 1 |
| src/mid.7z 解压内容 | src/mid | 76 | 65 | 11 | 0 |
| templates/ch32f207-uv5 - 副本 | ch32f207-uv5 | 303 | 17 | 254 | 32 |
| templates/ch32f20x-uv5 - 副本 - 副本 | ch32f20x-uv5 | 361 | 83 | 222 | 56 |
| templates/ch32f20x-uv5me | ch32f20x-uv5 | 621 | 83 | 225 | 313 |

templates/src 独有路径为 cpu/stm32f10x/CMSIS/Device/ST/Include/cmsis_version.h。部分差异来自旧工程输出。当前 EVB 构建未发现对这些副本的依赖，外部交付用途仍需确认。保留原件和 inc/config.h。只在 CVM0146 UV5 导出时排除 src/include/ulp/config.h 中的 CH32 配置和公共头目录里的示例、脚本、PDF。

EVB 的 comm_signals.o 有未引用段被链接器移除，删源文件未必节省固件空间。comm_service.c 仍有其他生成模式使用。两者均保留。

## 交付复核

归档在 outputs/evb-20261221-stage7/。源码基于 bcc25c2 加工作区改动，版本号不能唯一标识工作区。以 SHA256.txt 核对固件和 ZIP，以包内 SOURCE_SHA256.txt 核对文件。

- debug、no-shell、export-check 各保存工程配置、版本、编译日志、HEX、AXF、MAP、调用图和 ram-symbols.csv。legacy.csv 保存历史文件比对，host-regression.log 保存主机测试。
- CVM0146-EVB-debug.zip 用于复建 EVB 调试版。包含固定配置、链接脚本、生成代码、两份 DBC、产品 JSON 和生成工具。更换产品或运行完整 Kconfig 流程仍需主仓库。
- 解压后核对 109 个工程条目和构建来源，重新生成的 20 个文件逐字节一致。原工程、独立导出、解压复建的调试 HEX 摘要相同。三次调试构建和关闭 Shell 的构建均为零错误、零警告。解压编译日志见 unpacked-build.log。
- 结论限于本次 EVB UV5 配置。其他 MCU、IAR、运行时峰值和量产放行未覆盖。
