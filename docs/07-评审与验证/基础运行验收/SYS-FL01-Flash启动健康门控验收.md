# SYS-FL01：Flash 自动加载启动健康门控验收

**状态：软件和目标验证通过，实板未测。** 基线 `d0ba735`（Flash04）。不改变 EEE 配置、DFlash、SDK/reg、既有产品分区或存储语义。本轮修复系统启动准入，不实现 Flash05。

## 1. 缺陷和原厂事实

原厂 CVA-CVM014x-RM-001 V2.5 p336 §32.4.1：Flash 复位时屏蔽 CPU 的访问，复位操作完成以 FL_DONE 为标志。p337–338 §32.5.2：EEEVLD=0 也可能是配置加载失败；自动加载错误 FL_ERRF 置位时芯片可靠性不能保证，建议 POR 时检查、上报后停止系统继续运行。

原实现 [sys_cvm0146.c](../../../src/lib/sys/sys_cvm0146.c) 在 Mcu_Init 和复位采集后直接进入平台及产品服务。只有私有 Flash 命令执行入口检查这两个标志，故关闭 NVM、甚至从未提交 Flash 命令的产品也可能进入正常控制。本次把硬件事实纳入既有启动准入，而非增加新的系统状态管理器。

## 2. 改动后的正常与失败路径

```text
Reset_Handler → SystemInit → C 运行环境 → main
  → sys_init
     → 原厂 Mcu_Init（初始化并绑定外设句柄）
     → 可选复位事实采集
     → 一次完整 FSTAT 读取并保存 startup_flash_fstat
     ├─ FL_DONE=1 且 FL_ERRF=0 → 原 timer / __sys_init / time / GPIO
     │                          → LED / Console / WDG → __sys_ready
     └─ 其它 → 停在原有风格的等待循环，不进入上述后续步骤
```

状态判定采用原厂 `FtfcRegType.FSTAT` 的一个 volatile 原始读取，使用原厂掩码判定。原厂 SDK 没有提供一整字快照 getter；不复制地址定义、不读改写 FSTAT、不清错误或发命令。文件内静态 volatile 原值供调试查看，不新增用户 API 或跨复位保持声明。

| FSTAT 事实 | 整机正常启动 | 存储资格 |
|---|---|---|
| FL_DONE=1 / FL_ERRF=0 / EEEVLD=0 | 继续原有顺序 | 仍须 Flash04 独立准入 |
| FL_DONE=1 / FL_ERRF=0 / EEEVLD=1 | 继续原有顺序 | 软件 FEE 拒绝 |
| FL_DONE=0 / FL_ERRF=0 | 停止后续正常启动 | 未确认 |
| FL_ERRF=1（任意 FL_DONE/EEE） | 停止后续正常启动 | 不可使用 |

EEE 正常开启不是整机加载故障。其它既有 ECC/总线标志仍按 Flash 存储合同处理，本次不扩大整机停机条件。不存在无界 Flash 查询或新超时等待；FL_DONE 未确认即停止后续产品控制。

## 3. 边界与实现复核

Mcu_Init 不是纯内存操作：原厂初始化可能关闭 I²C、清 SPI/UART FIFO、禁用 PWM mux；FlashDrv_Init 原已有 EEE 状态读取。因此“一个读取”指本 SYS-FL01 新增健康快照，并不宣称整个启动只访问一次 FSTAT。门控之前已经运行原厂 startup/SystemInit 和 Mcu_Init；C 代码能运行才有机会检查，不能证明芯片最早期冷启动可靠、所有 IRQ 未运行或引脚已经电气安全。已有看门狗可能独立产生复位，门控不主动喂狗、复位或开输出。调试器快照不是永久日志，复位后可能覆盖。

不增加设备管理器、OSAL、RTOS 配置、公共 Flash API 或额外 Kconfig。该检查不依赖 CONFIG_FLASH_NVM/Console，所有 CVM0146 产品走同一个系统入口。Flash03 的唯一命令所有者规则仍保持；源审计只增加 sys 文件中的精确只读表达式许可，不允许在该处调用旧 SDK 发令、写寄存器或清标志。

## 4. 软件验收

| 验证 | 结果 |
|---|---|
| 原实现红测 | 真 sys_init 编译执行；8 种 NVM/RST/Console 组合 × 9 状态，48 故障错误进入 ready，24 个健康对照进入 ready |
| 候选矩阵 | 72/72，48 异常停在 MCU/可选 RST 之后，24 健康对照启动顺序不变；模拟 FTFC 全寄存器内容不变 |
| 既有回归 | WDG 3、SysTick 2、RST 1、系统运行 3、Flash/NVM/FEE 5，均通过 |
| 源码门禁 | 3/3 unittest 方法；仅允许 sys 的精确单次读取，重复读取、写入、旧 SDK、私有调用负例仍拒绝 |
| 双独立复审 | GPT-6.2 Astra High 功能 PASS；GPT-6.2 Sol High 规范 PASS，同一生产文件 SHA；专门验证启动门、原厂保持、错误优先级、所有产品共用、诊断边界 |

最终去除 Host C 中三目表达式后，一次完整 18/18 Host（86.669 s），历史红测 72 项也重新运行确认。最终验证日志 SHA-256：`38d333be87dbb240750d62e5e97aa3bda54d454ff05c4b1445dd2b9d71acfca3`，原始日志留本地。

## 5. 目标与硬件证据

MDK / AC6.24 原生目标五个全量构建均 0 错误、0 警告；全部编译清单只变化 sys_cvm0146.c，原厂 SDK/reg 与配置保持不变。比较基线为 Flash03 已构建的相同生产输入，版本字符串从 da40cb8 变为 d0ba735，不能把 HEX 全部差异归为门控。

| 目标 | 编译单元 | Code / RO / RW / ZI（B） | 相对基线 Code / ZI |
|---|---:|---|---|
| EVB | 118 | 226188 / 13140 / 2624 / 23636 | +40 / 0 |
| TurnLamp | 80 | 90492 / 2436 / 488 / 9556 | +44 / +4 |
| Body Demo | 83 | 123024 / 3396 / 1088 / 10536 | +44 / +4 |
| A1 | 85 | 130108 / 3444 / 1176 / 10556 | +44 / +4 |
| A2 | 89 | 148812 / 4700 / 1176 / 10956 | +44 / +4 |

五映像 MAP/fromelf 自动核验：只新增本门控的一次 FSTAT LDR、一个 4 B RAM snapshot 写入、0x600 与 0x200 比较及失败 NOP 自环，正常服务调用在门控之后；A2 在门控前保留原复位采集。四个无 NVM 配置、三个无 Console 配置均保留门控。原厂 Flash 仍只链接 Init/GetEeeEn，FTFC 三向量仍为原厂弱自环。四个非存储目标实际 ZI 增加 4 B，EVB 由于链接布局变化净 ZI 不变。

EVB 候选 HEX SHA-256：`e4409d1b1e677e9c71d378d9eb695d7e21bba2ea06b44217f318261b56d8ca91`；五向量/调用图审计 SHA-256 `7ed1ab9ad47e079ba061e2e2f9d5bf244ba7cb2c5688c4d4574c7099f604eedc`；门控指令审计 SHA-256 `2e228fe219a184c6b16fb210b8c161a3fed6fdc2299dcb6fc0d3e2ada2e0de1b`。原始构建证据留本地。本轮仅五原生目标，未重新运行 Flash03 已验证且未改的导出链。

实物未测，不声称电气安全或跨复位恢复。原厂明确 POR/低功耗唤醒自动加载；普通软复位时 FL_DONE 的保留/更新未在本轮实物确认。真实 POR、软复位/待机恢复等需分别核对 FSTAT 健康状态与启动可观察点；错误注入仅 Host 模型。不得为获得实板故障而擅自改变信息区、强制 ECC 或掉电。

## 6. 文件范围

主要生产改动仅 `src/lib/sys/sys_cvm0146.c`。Host 使用真实源码和厂商寄存器布局，启动调用顺序和异常停止由隔离模型观测；既有启动测试增加健康默认寄存器模型。测试共 10 件：新建 `sys_flash_startup.c`、`test_sys_flash_startup.py`；更新 `rst_snapshot.c`、`systick_startup.c`、`wdg_startup.c` 及各自 `test_*.py`（健康的原厂寄存器替身，不改原断言），以及 `flash_owner_guard.py`、`test_flash_owner_guard.py`（严格单次只读许可）。
