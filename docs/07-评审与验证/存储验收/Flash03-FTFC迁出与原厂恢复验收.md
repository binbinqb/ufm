# Flash03：FTFC 迁出与原厂恢复验收

**结论：隔离组合候选软件与目标验收通过，获准分单元合入主线；未上板。** 基线 `da40cb8`。2026-12-26 首先批准隔离恢复三份原厂文件并做软件验证，验收后再次明确批准分单元合入主线及推送。不包含信息区、EEE、DFlash 写擦或烧录。前置方案见 [Flash02 评审](Flash02-SDK补丁迁出评审.md)，现行接口见 [Flash 设计](../../03-框架设计/存储层/Flash设计.md)。

## 1. 为什么迁出

历史 FLASH-01 补丁提供 checked 命令与超时隔离，同时约束原厂旧命令和 IRQ。Flash03 不删这些安全语义，而是让 UFM 成为唯一发令者，让 SDK 恢复原厂。不存在可发布的中间双所有者版本。

```text
NVM → FEE → flash_cvm0146 (分区、分段、公开结果)
                       ↓
             flash_ftfc_cvm0146 (私有实现)
                  gate → FCCOB → launch → terminal
                                └→ quarantine
                       ↓
       原厂类型、掩码和单掩码访问函数 → FTFC
```

正常启动继续由 SDK 初始化实例；实际生产不得调用旧 SDK 发令、私有接口不得绕过分区包装层，不开启 FTFC 命令完成 ISR。完整操作由单一前台上下文串行执行。

## 2. 范围与原厂一致性

| 文件 | 变化 |
|---|---|
| `src/drivers/flash/flash_cvm0146.c` | 改内部调用与说明；保留公共 API、区域边界、返回值和步进 |
| `src/drivers/flash/flash_ftfc_cvm0146.c/.h` | 迁出 checked 命令、状态/超时、原厂寄存器访问；私有接口 |
| `src/drivers/flash/Makefile` | 增加一个私有实现对象 |
| `scripts/tests/flash_cvm0146_test.c`、`nvm_cvm0146_checked.c`、`test_flash_cvm0146.py`、`test_nvm_cvm0146_checked.py` | 保留原功能及历史保护，加入命令轨迹、完整介质差分和校验超时 |
| `scripts/tests/flash_owner_guard.py`、`test_flash_owner_guard.py` | 入口约束及实际负对照 |
| `src/cpu/cvm0146/SDK_PATCHES.md` | 独立厂商文件恢复记录与授权边界 |

三份厂商文件与原始 SDK 包和 Git 初始导入 `50d796a` 完全一致：

| 相对 sdk/ | SHA-256 |
|---|---|
| drivers/flash/flash_drv.c | `ee54ca4f9cb067bae04ce5f985f7fe3d0f31fd09dce50fb45b07b83d0aa71fda` |
| drivers/flash/flash_drv.h | `6d9dce64af0988afccea0acf1a114e0d9bbb0139a4ebefab69dd4f651eb3b5ac` |
| reg/ftfc_reg.h | `e2a618f1d9a5b0f24a0ce88678df945781807373e4fbe14966dd06bfcb1aea5e` |

142 个受跟踪 SDK/reg 文件中仅这三份变化；其余 139 份（包括 fccu_reg.h）不变。公共 `flash.h`、FEE/NVM、产品配置、介质格式均不变。

## 3. 独立审查

| 模型与任务 | 验收要点 |
|---|---|
| GPT-6.2 Astra High，独立功能审查 | 9 个 checked 私有函数及 8 个公共包装、范围、映射函数归一比较，行为保持；检查旧 SDK/IRQ/私有接口旁路 |
| GPT-6.2 Sol High，独立规范审查 | 源码、Doxygen、版权、命名、调用关系、SDK 差异和公共接口；三个术语/调用顺序注释修正 |
| GPT-6.2 Sol High，测试与故障注入 | 真实候选 C 与历史 C 分别构建；命令、参数、返回、完整介质逐项对照 |
| GPT-6.2 Sol High，实际目标构建 | 原生工程生成、AC6、MAP/AXF、向量、导出及资源对照 |

原本 SDK checked 状态变量的 volatile 曾供旧 ISR 观察；迁出后只有单一前台所有者读写，不用于同步。首次 EVB 原生构建发现私有头的 SDK include 路径错误，修为与现有 mcu.h 一致的 `drivers/flash/flash_drv.h`，无厂商修改；严格 GCC 仅使用 SDK 根与 reg 目录的语法检查通过。此问题说明 Host 额外搜索路径不能取代真实目标构建。

## 4. Host 验收

最终私有头 include 修正后，七项 unittest 方法一次运行 **7/7 PASS（60.665 s）**，历史差分已启用。以真实历史与候选 C 分别编译，而不是以假 Flash 实现替代命令主体。

| 验证 | 结果 |
|---|---|
| Flash 模型 | 历史保留旧 SDK 门控场景；33 个共同场景逐条对比完整 16 B FCCOB 命令轨迹、状态/输出、整个 128 KiB 模拟介质字节，一致 |
| 新增超时 | 编程后比较、读取 ECC 预检、读取后比较各自独立注入超时；晚完成/缺失 FL_DONE/错误/挂起仍隔离 |
| NVM 联合 | 16 个联合场景完整命令轨迹及 2 KiB 持久介质字节一致 |
| 冷启 / GC | 70 份中断镜像各两次独立重建；23 操作错误、8 介质异常、4 容量场景通过 |
| 所有权 | 当前生产源码 token 审计、真实旧 SDK 引用及内联寄存器写负对照、私有入口和别名控制通过 |

最终 Host 日志 SHA-256：`71850bb0baa871cce1b881f35b91a88f36f55be4bc2acebdca167482f066174c`，原始日志留本地，不随公开文档提交。

```text
# PowerShell: set to a CLEAN checkout of da40cb8 (historical driver).
$env:UFM_FLASH_HISTORICAL_ROOT = '<historical-checkout>'
cd scripts/tests
python -B -m unittest -v test_flash_cvm0146 test_nvm_cvm0146_checked test_nvm_storage test_fee_init_media test_fee_gc test_flash_owner_guard
```

未设置 UFM_FLASH_HISTORICAL_ROOT 时仅运行候选与常规模型回归，不声称执行历史差分。

源码审计是构建发布的必要检查之一；目前并非 `make prj` 的自动步骤。负对照包括实际 GCC 编译产生旧 SDK 未定义符号的调用、无独立链接符号的 always_inline 寄存器写、非法私有调用及寄存器别名。静态 token 检查不能证明任意指针算术或二进制库都无旁路，须结合目标链接及反汇编核对。

## 5. 目标验收

使用原生工程生成与 MDK5.43 / ARMClang 6.24 全量重建，五个目标均 0 错误、0 警告。EVB 存储启用，其他四个目标未启用该存储链，故其不构成 Flash 命令运行测试。

| 目标 | 编译单元（基线→候选） | Code / RO / RW / ZI（候选，B） | HEX 对照 |
|---|---:|---|---|
| CVM0146 EVB | 117 → 118 | 226148 / 13140 / 2624 / 23636 | 变化；Code −16 B，其余不变 |
| TurnLamp | 80 → 80 | 90448 / 2436 / 488 / 9552 | 逐字节相同 |
| EVB Body Demo | 83 → 83 | 122980 / 3396 / 1088 / 10532 | 逐字节相同 |
| A1 受管试点 | 85 → 85 | 130064 / 3444 / 1176 / 10552 | 逐字节相同 |
| A2 冷启探针 | 89 → 89 | 148768 / 4700 / 1176 / 10952 | 逐字节相同 |

EVB 候选 HEX SHA-256 `90ece7539f17af1bce9c50ee38dfe1e44649868d702a7c7635c98a4d0dac8adf`，AXF SHA-256 `2767551ebb3e69932d5f0f5d9dcc87156470ae37d7388baa41968906247d0ae4`。以上为隔离组合候选产物（保留基线版本标识以对照），不是本提交重新生成的镜像，也不是板上固件。

EVB 最终 MAP/fromelf 只保留厂商 `Mcu_Init → FlashDrv_Init → FlashDrv_GetEeeEn`，私有 checked 入口与状态来自 `flash_ftfc_cvm0146.o`。旧命令、IRQ handler 和完成 IRQ 启用函数都不在加载镜像；FTFC IRQ18/19/21 向量指向原厂弱处理自环。实际编译源码检查无 NVIC/CCIF_IE 启用路径。反汇编直接 FTFC 基址引用仅 MCU 初始化及 SystemInit 的读时序设置；这不排除任意计算出的地址，必须与源审计结合。

**导出：** `make export` 成功，私有头及 118 个编译输入逐字节一致（Windows 汇编文件名 `.S/.s` 大小写差异经相同字节校验，工程仍以 `.S` 预处理）。独立导出工程实际 AC6 118/118 单元、0 错误、0 警告，导出与原生候选 HEX 逐字节相同；六个最终映像的旧 SDK 入口及 FTFC 向量检查均通过。

## 6. 剩余风险和准入

Host/目标均不能证明实际硅片的写擦、ECC 总线异常、RWW、最坏执行时间或真实掉电恢复。实板先前观测 EEE 有效，仍不具备软件 FEE 写擦准入，不改变 EEE 门控。Flash04 独立确定硬件介质条件；Flash05 另获批准后在明确的独立区域测量。

不变的命令状态：超时锁存首地址、操作码；晚完成仅观察、不解除隔离、不补报成功；ACCERR/PVIOL 只按命令所有权清除，ECC 和总线证据保留。没有扩大公共接口、加入 RTOS、增加自动重试或改变记录冗余。
