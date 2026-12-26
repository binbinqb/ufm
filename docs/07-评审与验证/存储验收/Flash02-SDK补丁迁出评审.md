# Flash02：FTFC 命令所有权与原厂补丁迁出评审

**状态：设计评审完成，Flash03 尚未实施。** 基线为 Flash01 `e1141e4`。现行接口见 [Flash 设计](../../03-框架设计/存储层/Flash设计.md)，本篇记录迁出决策和准入证据，不替代现行实现。

## 1. 目标及边界

CVM0146 为唯一交付 MCU。默认存储链为 DFlash + 软件 FEE + NVM；硬件 EEE 关闭是该链的介质资格条件，信息区由独立生产配置负责。保持目前 128 KiB 驱动窗口、试点扇区 64/65（各 1024 B）、8 B phrase 及记录格式。FEE 决定擦除权，Flash 只负责可确认的物理操作。

现行 checked 扩展已有有效性证据，但被维护在原厂驱动文件中。目标是将其移到唯一的 UFM FTFC 命令执行者，从而恢复供应商文件原状。**恢复原厂文件不等于退回原厂阻塞行为，也不等于删除隔离机制。** 不增加 MemIf、OSAL、作业队列或 RTOS 专用驱动，不修改 NVM/FEE/APP 公共 API。

~~~text
APP → NVM → FEE → 产品分区 → flash_cvm0146.c
                                      │
                              私有 FTFC 命令实现
                                      │
                       原厂类型、掩码和寄存器访问函数
                                      │
                                     FTFC

启动：Mcu_Init → FlashDrv_Init（实例及读取几何）
时钟：SystemInit → FCNFG 总线读时序（启动阶段）
~~~

## 2. 下一版正常路径（设计目标）

FEE 对扇区 64 内地址 0x10010040 提交 8 B 数据 `41 00 00 00 00 00 00 00`。

1. `flash_program` 校验显式分区、地址和长度，调用 `flash_probe`。
2. 私有命令入口检查控制器、前置状态及 EEE 资格，配置原厂 FCCOB 地址和参数，发出 Read1s。
3. Read1s 终态证明空白后，由同一所有者下发 phrase 编程，再使用独立的 phrase 比较命令验证期望值。
4. 比较成功后 `flash_program` 返回 FLASH_OK；FEE 继续其载荷及索引提交。
5. 后续读取从同一分区开始。证明非空的 phrase 经 ECC 预检、两次对齐 32 位读取、状态观测及比较后交付请求字节。

正常路径的指令顺序、参数、返回码、分区含义与 Flash01 一致。迁出是所有权调整，不是额外协议或介质格式重写。

## 3. 控制状态及失效合同

~~~text
                   入口合法、控制器可用
READY ─────────────────────────────────→ PREPARE（逻辑阶段）
  ↑          门检拒绝、未发令                     │
  └─────────────────────────────────────────────┤
                                                ▼
                                                IN_FLIGHT
                         可信终态（包括明确失败） │
                     READY ◀────────────────────┤
                                                │ 超限/终态不可信
                                                ▼
                                           QUARANTINED
                                                │ 被动观察
                                                └── QUARANTINED
~~~

PREPARE 是一次调用内的步骤，不要求额外持久状态变量。公共操作由唯一前台上下文完整串行执行，从首次门检至最后一次校验及输出交接；不能把现有 volatile owner 当作 RTOS 互斥锁。将来任务模式首先保持单一存储任务调用者，确有多调用者需求再设计请求交接。

| 条件 | 合同 |
|---|---|
| EEE 有效、自动加载未完成、控制器忙、擦除挂起、完成中断已开启 | 发令前拒绝 |
| 前置 ECC 或总线粘滞错误 | 保留证据，拒绝操作 |
| 旧 ACCERR/PVIOL | 仅清快照中命令自身拥有的 W1C 位，并复核 |
| Read1s 比较不符且无更高优先级错误 | 确认非空 |
| 编程或比较命令失败 | 返回明确错误，已写前缀不撤销 |
| 已发命令未获得可信终态（含擦除挂起） | 返回 FLASH_OUTCOME_UNKNOWN，锁存首个地址和操作码 |
| 隔离后 CCIF 后来置位 | 仅观察；还须 FL_DONE、无 FL_ERRF、无擦除挂起才标记 late observation，原请求不补报成功 |
| 隔离后重新初始化普通 C 对象 | 不解除隔离 |
| 任意旧发令入口或 IRQ 回调可绕过所有权 | 禁止发布该候选 |
| 总线访问导致异常 | 现有状态返回不足以捕获所有 BusFault/HardFault；不得承诺一律返回 enum |

判空失败时不发布 blank；读取失败时调用者丢弃全缓冲。一次整字 volatile FSTAT 快照用于同一次错误判定。原厂字段读函数用于独立检查 FCNFG；原厂单掩码写函数用于 CCIF、ACCERR、PVIOL，不采用读改写整个 FSTAT。

## 4. 迁出位置及所有权

| 文件（拟变更，尚未实施） | 责任 |
|---|---|
| `src/drivers/flash/flash_cvm0146.c` | 保留分区检查、步进、返回码与五个公开接口；替换内部调用 |
| `src/drivers/flash/flash_ftfc_cvm0146.c`（新增） | 私有 checked 命令、状态快照、唯一命令所有者、隔离观察 |
| `src/drivers/flash/flash_ftfc_cvm0146.h`（新增） | 同目录私有接口及仅必要内部类型；不进入公共 include |
| `src/drivers/flash/Makefile` | 选择同一 CVM0146 私有实现 |
| `scripts/tests/test_flash_cvm0146.py`、`flash_cvm0146_test.c`、`test_nvm_cvm0146_checked.py` | 真实候选实现接入原控制器模型、差分、负对照 |
| `src/cpu/cvm0146/sdk/drivers/flash/flash_drv.c/.h`、`sdk/reg/ftfc_reg.h` | **另获明确批准后**，逐字节还原原厂原件；责任迁出与台账更新 |
| `src/cpu/cvm0146/SDK_PATCHES.md` | 记录批准范围、还原依据、风险和验收 |

私有层可直接从原厂 `FtfcRegType` 的 `FSTAT` 成员（`regs->FSTAT`）取得一次 volatile 整字读；不定义第二套寄存器地址或掩码。其余复用原厂公开 inline 接口。公共 `flash.h` 保持不变，避免再定义内容等价的公开结果类型。原厂版权、许可与来源保留。

当前原厂扩展不仅新增 checked 操作，也给旧命令和中断回调增加所有权检查。因此**不能先撤销补丁再补驱动**。实际迁出须在隔离候选构建中一次闭合全部消费者，不交付中间存在双命令所有者的版本。原厂 `FlashDrv_Init` 仍被 SDK 通用 MCU 初始化调用；不以彻底移除 flash_drv.o 为验收目标。旧发令、FlexRAM/EEE、Info、mass erase、保护修改及 IRQ 回调全部不得进入可达的运行路径。原厂 C 源保留原样，由项目源码约束、链接裁剪和检查脚本保证入口边界；若检查未闭合，则保留现有已验证补丁，不回退。

## 5. 与 Flash02 对照的验收要求

| 检查 | Flash03 准入结果 |
|---|---|
| 原厂原件 | 三个文件 SHA-256 与既有导入及原厂逐字节一致；fccu_reg.h 不变 |
| API/区域 | 公共结果、几何、介质布局、所有现有失败行为不变 |
| 31 个 Flash 模型场景 | 全部保留，比较命令、地址、参数、写次数、错误及输出 |
| 历史旧 SDK 入口 | 保留历史基线隔离测试；候选以误接旧命令的源码/链接负对照证明检查有效 |
| 超时 | 判空、编程、擦除及读/编程后比较分别注入超时；晚完成、FL_DONE 缺失、FL_ERRF、挂起不得解除隔离 |
| W1C/ECC | 保留 prepare 前后、命令 launch、AHB 读取故障注入；不丢弃异步证据 |
| EEE 及边界 | EEE/board-fstat/未就绪/前置 ECC 或总线粘滞错误零发令；旧 ACCERR/PVIOL 按门检复核；越界不改输出 |
| 联合存储 | 现有 NVM/FEE/GC 测试，按冷启结果、介质镜像或命令轨迹作基线差分；不把 UNKNOWN 变成判空或擦除许可 |
| 目标构建 | EVB、TurnLamp、EVB Body Demo、A1/A2 的真实 AC6 构建；MAP/交叉引用/反汇编检查所有旧发令函数和 FTFC 向量、IRQ 启用；核对静态资源差异 |
| 唯一写入者 | 禁止未授权源进行 FTFC 发令、FlexRAM/EEE/保护写入，故意加入旧命令调用应使检查失败；保留无发令的 MCU 初始化 |
| 代码规范 | 两个独立审查；英文 Doxygen、关键中文说明，文件调用关系、明确变量名、无不必要抽象 |

**超时计数不是时间预算。** 当前 checked 预算为 1000000 次轮询；Flash03 保持该行为，实际时间和任务阻塞由合格独立介质上的 Flash05 测量确定。厂商数据手册表 23 的系统/Flash 频率和 EEE 条件不得直接外推到本产品。代码、向量、ISR 和数据读取所在物理块需核对 RWW 约束；不能默认整个 RAM 执行必要，也不能默认所有中断和 DMA 均无影响。暂不引入异步命令状态机，测得裸机截止时间不满足时再议。

## 6. Flash04/Flash05 与三备份边界

Flash01 实板恢复后采集 FSTAT=0x00101280、EEEVLD=1。此前跨扇区探测返回 FLASH_ACCESS；模型可复现零发令。这仅证明目前不具备软件 FEE 写擦准入条件，不证明 DFlash 已损坏或某个指定地址可安全擦写。

Flash04 独立研究 EEE 关闭配置、POR 生效、保护区和产品分区确认。信息区配置、DFlash 写擦及数据风险需另行取得明确授权；不为通过验收取消 EEE gate。Flash05 在符合条件的独立开发板、专用空白区域实施读写、判空、耗时与故障测试。

“三备份”须先澄清语义，不属于 Flash 命令迁出。

| 冗余对象 | 目前的机制 | 下一阶段评估 |
|---|---|---|
| FEE 扇区状态元数据 | 首尾各 64 B；8 B marker 内已有两份 4 B 标记值 | 三份元数据的判定、提交和冲突恢复 |
| FEE 物理扇区 | 两个 1 KiB 扇区轮换不代表两份持久逻辑数据 | 三扇区是否提高 GC 和异常隔离能力，容量及旧格式迁移 |
| NVM REDUNDANT | 可选逻辑块 main+backup；当前试点为 NORMAL | 关键块按产品选择三份独立数据副本、代际/CRC/提交语义以及写入成本 |

三扇区不等于三副本；同一擦除单元内三份标记也不等于介质独立容错。FEE01/NVM01 分别设计上述内容。不得只修改扇区数量或简单多数投票，必须先定义新旧代际、掉电恢复、迁移及容量寿命验证。

## 7. 本轮实际证据

| 类别 | Flash02 基线结果 |
|---|---|
| 源码审查 | 两位独立审查均支持迁出方向，条件为闭合所有权及明确批准 |
| Host Flash | 31 个场景全部通过，旧入口隔离、超时、晚完成、EEE 和错误分类均覆盖 |
| Host NVM/FEE | 联合边界和冷启、NVM 数据完整性、FEE 冷启、GC 全部通过；GC 70 个切断镜像各两次冷启 |
| Host 总结 | 5 个 unittest 方法均通过，执行 35.064 s |
| Flash03 候选 Host | |
| Flash03 目标构建 | |
| Flash03 实板 | |

本轮没有变更固件、原厂 SDK/reg、EEPROM 信息区或板上数据；未新建固件镜像。Flash01 的板测仍按原有验收记录解释。下一阶段必须经批准才能还原三份原厂文件；任何测试中间版本不得替换在用产品。

## 附录 A：核查来源和确切差异

- Git 初始导入 `50d796a`、厂商补丁 `636c7ab` 和当前 `e1141e4`；[SDK 台账](../../../src/cpu/cvm0146/SDK_PATCHES.md)。
- 原厂 M01xx SDK 中三份文件与 Git 初始导入原件逐字节一致，SHA-256 见台账。额外核对 fccu_reg.h 原件、初始导入、当前三者一致。
- [flash_drv.c](../../../src/cpu/cvm0146/sdk/drivers/flash/flash_drv.c)：103–380 行 checked 内核，382–398 行旧阻塞等待，旧接口和 IRQ 的所有权检查亦属于补丁范围。
- [flash_drv.h](../../../src/cpu/cvm0146/sdk/drivers/flash/flash_drv.h)：192–255 行 UFM checked API/类型；[ftfc_reg.h](../../../src/cpu/cvm0146/sdk/reg/ftfc_reg.h)：170 行原厂 volatile FSTAT，189–194 行 UFM getter。
- [flash_cvm0146.c](../../../src/drivers/flash/flash_cvm0146.c)：82、119、149、171、186 行当前唯一生产 checked 消费者；[nvm_cvm0146.c](../../../src/mid/nvm/nvm_cvm0146.c)：产品绑定。
- [mcu.c](../../../src/cpu/cvm0146/sdk/mcu.c)：90 行初始化；[system_cvm0146.c](../../../src/cpu/cvm0146/system_cvm0146.c)：117、155 行设置总线读时序。当前源码未发现其他业务发令入口，尚不代表未来候选链接闭合。
- RM V2.5 §32.3.4.1、§32.3.5.2–5.6、§32.5.2，pp.325–326 的 RWW、p.336 的写擦中断恢复；Datasheet V2.2 表 23；ECC 应用指南 V2.0 p.9；Errata V2.3 表 1。引用为定位，不复制原厂内容。
- [Flash Host](../../../scripts/tests/test_flash_cvm0146.py)、[NVM/FEE 联合 Host](../../../scripts/tests/test_nvm_cvm0146_checked.py)、[NVM 存储](../../../scripts/tests/test_nvm_storage.py)、[FEE 冷启](../../../scripts/tests/test_fee_init_media.py)、[FEE GC](../../../scripts/tests/test_fee_gc.py)。
- 模型重新运行：`python -B -m unittest -v test_flash_cvm0146 test_nvm_cvm0146_checked test_nvm_storage test_fee_init_media test_fee_gc`（从 scripts/tests）。
