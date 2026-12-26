# UFM 单平台总体架构与演进路线

**2026-12-25 · 当前平台政策与演进总纲。** 以 CVM0146 / Keil ARM Compiler 6 为唯一当前交付目标，保留独立 C99 Host 验证。本文是 01 总体设计的平台范围和演进路线现行入口：原总体建设目标、EVB 试点目的及 02 已确认的系统功能合同继续适用，涉及当前平台支持范围的差异以本篇为准。[S0–S2 软件与构建验收](../07-评审与验证/平台收缩验收/S0-S2-CVM0146单平台验收.md)已完成，并已补充洁净公开候选的独立 Host 与目标构建复验；S3.1 首个 [RST01 复位快照专项](../07-评审与验证/基础运行验收/RST01-CVM0146复位快照验收.md) 已通过现场及洁净候选的软件/目标验收，无新实板；[CLK01 固定生产时钟配置专项](../07-评审与验证/基础运行验收/CLK01-固定生产时钟配置真实性验收.md)已完成现场软件与实际目标构建、洁净相关 Host 与实际原生生成等价复验，无新实板。下一项 TIME/IRQ 先做预研及设计评审。其余 S3 单元按各自实际证据推进。后续具体单元及动态状态在相应阶段的[后续工作执行基线](../06-开发与交付/UFM后续工作执行基线.md)更新。A2 实板及其他产品验证保持各自边界，不由本次平台验收代签。

## 1. 要交付什么

UFM 是面向车身 BCM/IDM（乘用车、商用车和农机）的轻量级基础软件。新产品以真实原理图、器件、通信矩阵、诊断和功能需求为输入，复用基础能力、补齐缺失芯片和功能，主要开发产品差异；交付的是可构建、可验证、可诊断、可回退的产品工程，不是一组接口或单一 EVB 程序。

| 维度 | 唯一当前交付承诺 | 不承诺 |
|---|---|---|
| MCU | CVM0146 / Cortex-M4；现有 MCU_CVM0146FMLQ、START_FROM_FLASH 目标配置 | 其他 STM8/STM32/CH32/N32/HC32/CH579 等历史目录继续支持 |
| 目标工具链 | Keil MDK UV5 + ARM Compiler 6（armclang/armlink）；UFM 自有 C 按 C99，既有启动 ASM 和原厂 SDK 保留；归档实际版本、镜像和 MAP | IAR/AC5/GCC 目标兼容，或为任意工具链建设包装层 |
| 主机 | GCC/Clang C99，用真实纯 C 模块、适量硬件替身、Host-SIL 与 Python 测试 | Host 结果等价 MCU 的真实时序、寄存器和总线，或主机是另一目标平台 |
| 运行 | 默认裸机、1 ms 时基、可读的产品前台主线与有界中断交接 | 强制引入 RTOS、通用任务系统、设备注册中心、完整 AUTOSAR |
| 通信 | Classic CAN，按需启用控制器、CanIf、DbcComm/RTE、诊断及网络管理 | CAN FD、完整 J1939/LIN、全部诊断、全部硬件均已验收 |
| 器件 | 实际芯片 API，一个物理芯片实例拥有共享资源，允许换器件后改 APP | 通用 HSD/LSD 虚表、强制全 IO 经 RTE、抽象 device manager |
| 质量 | 功能正确、轻量、规范、可读、双审、分层证据、版本可复现 | 模拟、编译或一轮台架运行等价量产准入 |

唯一 MCU 不意味着把产品逻辑放入驱动；它让硬件相关实现只维护一份，保留纯 C/Host 的验证界面。以后确有产品需求再独立评审移植或其他工具链，不在本轮维持支持承诺。FreeRTOS 仅在裸机经过合理优化后仍无法满足已确定的真实产品预算时，才开展专项设计；业务与通信逻辑不直接依赖具体调度器，不提前建立 OSAL 或双运行后端。

## 2. 从实际工程确定边界

平台变更须以实际工作树、配置、目标编译输入、SDK/reg、已有证据和未提交的变化作为基线，不只看 Git commit。具体版本、哈希及资格记录由开发交付/专项验收维护，本篇只冻结可长期遵守的支持范围和职责。

### 2.1 三个产品、五个活跃预设

| 预设及 task | 实际入口 | 使用范围 |
|---|---|---|
| configs/cvm0146.config / TASK_CVM0146_EVB | src/tasks/cvm0146_evb/ | 默认参考产品；综合外设、存储、Shell、通信、诊断、RTE，非所有能力均验收 |
| configs/turn_lamp.config / TASK_TURN_LAMP | project/turn_lamp/ | 小型产品、模拟负载、最小发布基线 |
| configs/evb_body_demo.config / TASK_EVB_BODY_DEMO | project/evb_body_demo/ | 双 CAN、LED、RGB、按键/采样及 LOCAL/REMOTE 的普通产品示例 |
| configs/evb_body_demo_managed.config / 同一 Body Demo task | project/evb_body_demo/，CONFIG_CAN_MANAGED | A0/A1 受管直通专项，非普通产品默认 |
| configs/evb_body_demo_cold_probe.config / 同一 Body Demo task | 同一产品，额外 COLD_PROBE / console / redirect | A2 独立台架专项；0x0808 失败封闭已观察，正常 POR 开通待验 |

三个产品共享 src/boards/cvm0146_evb/ 的物理接线和资源。板级 cvm0146_evb 与 src/tasks/cvm0146_evb 产品职责不同，保留两者。新独立产品继续放 project/<产品名>/；不立即迁移旧 EVB，也不复制同一个产品两份。

### 2.2 现有正常构建关系

```text
configs/<preset>.config
  → scripts/prj.py cfg → .config
  → scripts/tkconfig/cfgc.py → autoconfig.h
  → scripts/prj.py check → make prj / detect_config
  → templates/cvm0146-uv5/Project.uvprojx + CVM0146_flash.sct
  → build/project.uvprojx + build/ulp/config.h
       ├ src/Makefile：CPU、板级、驱动、中间件
       ├ src/tasks/Makefile：现有 EVB
       └ project/<产品>/Makefile：独立产品
  → Keil UV5 + ARM Compiler 6
  → AXF / HEX / MAP + 版本、配置和输入指纹
```

实际根 Makefile 的 detect_config 与早期准入 gate 负责校验，prj_copy/prj_cfg/prj_add 是受管内部生成步骤。scripts/platform_config.py 集中检查平台/任务、C 配置头与 Keil 实际目标；scripts/prj.py do_cfg 在复制 preset 和删除旧 autoconfig.h 前先校验所选配置，无效选择不应改动活动工作区。两独立产品 refresh_keil.py 检查生成配置与实际工程目标后，再调整路径和复制 generated/ulp/config.h。不得手改生成头纠正依赖。实际模板 uAC6=1、Device=CVM0146，CVM0146_flash.sct 以 0x00000000 起的 1 MiB PFlash 建立当前应用链接布局；Bootloader/AB 尚未实现。src/cpu/cvm0146/Makefile 使用原厂启动、SDK 驱动与 reg 文件。

正式使用流程（复用现有工程生成和校验入口）：

1. 独立工作区执行 python scripts/prj.py cfg <认可名称>.config 或受支持的等价 Make 选择入口。
2. python scripts/tkconfig/cfgc.py .config autoconfig.h；python scripts/prj.py check .config；make prj（detect_config 再检查）。
3. 独立产品需要可打开 Keil 工程时，运行 python project/<产品>/refresh_keil.py build。检查实际宏、源、头路径、uAC6、scatter，再实际调用 Keil 构建。
4. Host 用 scripts/tests、project/<产品>/tests/run_host.py 与 tools/can_dbc_tools 的实际入口，输出归隔离工作区/outputs；若使用 SOURCE_DATE_EPOCH 做镜像差分，固定并记录其值。
5. 交付保存真实日志、AXF/HEX/MAP、编译输入 SHA、产品配置、工具版本和验收结果。make export 也必须使用同一配置校验，导出后干净环境复建。

2026-12-26 起，旧 MCU 源码、任务和工程模板通过 Git 基线 `c12b93d` 追溯。当前工作树只保留 CVM0146 平台实现。41 份旧预置移入测试目录，继续验证旧平台配置会被拒绝。范围与复验见[单平台构建第 5 节](../06-开发与交付/UFM单平台构建与历史平台归档.md)。本次清理不替代 TIME/IRQ 等专项评审。

## 3. 顶层层次与依赖

```mermaid
flowchart TD
    APP["产品 APP / 策略"]
    RTE["产品 RTE / 静态绑定"]
    COM["DbcComm / codec"]
    UDS["UDS → ISO-TP"]
    NM["ComM / CanNm / CanSM"]
    CI["CanIf / CanBuf"]
    DEV["具体芯片实例"]
    STORE["NVM / FEE"]
    DRV["CVM0146 驱动"]
    SYS["启动 / 时基 / IRQ / WDG"]
    SDK["原厂 SDK / reg"]
    CFG["板级资源 / DBC / 产品配置（构建时）"]
    APP --> RTE
    APP --> DEV
    APP --> STORE
    APP --> NM
    APP --> UDS
    RTE --> COM
    COM --> CI
    UDS --> CI
    NM --> CI
    CI --> DRV
    DEV --> DRV
    STORE --> DRV
    DRV --> SDK
    SYS --> SDK
    CFG -.-> APP
    CFG -.-> RTE
    CFG -.-> DRV
```

图表示职责和依赖，不要求每格新增文件或 runtime 转发。系统基础服务按实际依赖提供时间、中断、监测；CanSM 通过既有板级 hook 管理物理事务，ComM 和 CanNm 不直接写硬件。产品层是唯一了解本产品组合与策略的地方。公共模块依赖稳定类型和必要回调，不 include 客户 APP 或具体产品 comm.h。

| 层 / 实际路径 | 拥有的事实与允许的依赖 | 不做 |
|---|---|---|
| src/cpu/cvm0146/、src/lib/sys/、time/wdg | 芯片启动、SDK、IRQ、时钟、时基、关键保护，报告已确认状态 | 业务模式、客户 DBC、虚构初始化成功 |
| src/drivers/<外设>/、src/include/ulp/ | 具体 MCU 外设操作、硬件/ISR 所有权，公共 API | 客户灯光规则，假报新样本或真实负载反馈 |
| 具体器件实现 | 一个静态物理芯片实例管理 CS、总线事务、多个内部通道、采样和故障事实 | 通用 HSD/LSD 父类、每通道重复拥有芯片资源 |
| src/boards/cvm0146_evb/ 或未来实际板级 | 接线、PinMux、极性、ADC 资源、板级初态、硬件事务 | 业务输入解释、授权和故障后恢复策略 |
| src/mid/canif/ | 通道队列、路由、fence/gate、sticky 物理事实和上层 token 镜像 | 客户报文含义、NM/UDS 业务、冒称 TX done |
| src/mid/dbc/ / 产品 generated/ | 报文周期、时效、raw codec 与必要产品绑定 | 多份重复业务缓存，硬件引脚和授权判断 |
| src/mid/can_sm/、com_m/；CanNm 设计 | 单路物理生命周期、用户请求/产品允许、NM 逻辑阶段，分别持有各自事实 | 整机休眠、APP 输出、通用动态路由 |
| src/mid/isotp/、uds/ | 传输分段、诊断服务+会话事实，产品决定端点和权限 | 自动批准升级、不实的发送完成或硬件状态 |
| src/mid/nvm/（含 fee）/ Flash driver | 异步块操作、介质验证、完整性；Flash driver 负责硬件 | 产品何时保存，把受理入队表述为持久化 |
| project/<产品>/、src/tasks/cvm0146_evb/ | 产品 main、APP 规则、状态/模式、申请、输出唯一写者、许可、诊断策略 | 改 SDK 或在共享驱动掩盖个别客户行为 |

已有 can_bus_t、uart_bus_t、gpio_t 等对象边界服务真实的协议/板级消费者，保留。不因平台唯一就全量去掉对象，也不增加通用 registry。尤其真实高边、低边、模拟开关与 CS/ADC 共享资源按实际芯片建模，一颗芯片一次所有权；APP 可直接调用其公开 API。更换芯片允许修改产品，不牵连全部通信模块。

## 4. 从整机输入走到输出

以下是实际普通 EVB Body Demo 的 Host 场景走查（不是实车参数或新板测）：CAN0 0x120 LampCommand（6 B，200 ms 监督），CAN1 0x220 RemoteAuthority（2 B，300 ms 监督），CAN0 0x180 LampState（6 B，50 ms 周期）。

| 顺序 | 真实责任 |
|---|---|
| 启动 | Reset_Handler → SystemInit → C runtime → sys_init → body_demo_init；确认时基、必需保护与资源；LOCAL 等待输入 |
| 切换 | S4 按键稳定20 ms 后提交边沿，进入 REMOTE；comm_enter_remote() 对两路做产品 RX fence/授权失效，等待当前模式的新信号 |
| 授权 | 后续 CAN1 0x220 02 11（ALLOW，示例 tag）按原接收时标进入 CanIf、绑定与信号组；APP permission_update() 在本轮第一次取得授权时锁存两组当前 generation 基线，设置等待新命令 |
| 命令 | 再下一次有效接收，CAN0 0x120 39 2A F4 01 FA 00（wire_goldens.json 的手算向量）：红 ON、绿 BLINK、蓝线编码 INVALID、tag=0x2A、周期500ms、点亮250ms。APP 看到本组 generation 更新，按产品规则红常亮、绿闪烁、蓝取安全 OFF |
| 输出 | board_io 调具体 GPIO/PWM，记录命令受理与实际 pad 读回；产品状态与结果通过 demo_publish() 写入发送信号 |
| 报文 | CAN0 0x180 LampState 到期时，由生成绑定取当前状态/结果快照 → DbcComm → CanIf 排队 → Driver 提交；实际线路和光学效果有各自观测记录 |

来源：project/evb_body_demo/body_app.c 的 scan_keys()/permission_update()/choose_lamps()、comm.c 的 comm_enter_remote()/refresh_rx()、tests/wire_goldens.json、config/can0.dbc 与 can1.dbc。

**失效和恢复反例。** 若 0x120 在首次 ALLOW 同一批 RX 内到达，APP 锁存的是该批处理后的 generation，它不构成下一次新命令，远程输出仍等待。如果命令满200ms未更新，灯组失效；授权满300ms未更新，两个远程组失权；LOCAL 仍按自身允许条件运行。普通路径使用 bus_off_generation、port_gap、permit_gap、RX fence 和新鲜 RTE generation 恢复，不借用受管 CanSM epoch。受管专项才按物理 owner 的 epoch 与 actual 门确认，短断档后旧 period/命令不得恢复。设备命令成功与实际负载效果分开；本示例未验证真实高边功率负载、电流保护、静态电流或物理唤醒。

**当前普通 Demo（CONFIG_CAN_MANAGED 未启用）的前台实际顺序：**

```text
main → sys_init → body_demo_init
循环 sys_update → app_signal_tick
       │     ISR → 时标、样本、事件 → CanIf SPSC
       └→ comm_rx_run（观测物理状态/失效→有界 RX）
               ↓
       新毫秒：board_io_sample → body_app_step
                       → board_io_apply → body_events_publish
                       → demo_publish
               ↓
       comm_tx_run（已连接时）→ sys_feed
```

已有 CONFIG_CAN_MANAGED 专项分支（非普通 Demo）在 APP 决策与输出前增加 comm_finalize() / body_app_finalize_remote()，负责真实请求、状态复读和受管 gate。同轮有效 RX 与 APP 新请求先于正常停用提交。CanNm 逻辑调度尚是 B 设计；NVM 推进、整机休眠/健康策略是其他产品按需采用的未来系统动作，不能写成当前普通 Demo 已运行。完整目标产品仍保持此可裁剪主线，而非通用 scheduler。

ISR/前台写者明确，raw uint32 tick 与旧 deadline 区分，0 合法；同一 tick 可 drain 队列但不重复推进周期。全局 RUN、设备可用、最终输出许可不同，单路故障局部隔离；必需时基/保护未证停止正常业务。异步提交区分排队、驱动受理、真实完成；硬件不可证明就报 UNKNOWN/FAULT，不用空软件队列冒充物理停止。


## 5. 完整目标能力矩阵

状态：H/T = 已有 Host/软件或目标构建证据；局部实 = 受限实际板观察；存在 = 有源码但不能断定验收；设计 = 仅方案；待 = 按真实产品需求实现或验证。实际证据细目由 S0 对齐最终输入哈希；本表未新增任何测试结论。

| 能力域 | 当前实现 / 证据 | 缺口与验收边界 |
|---|---|---|
| 启动、Clock、IRQ、SysTick、时间与前台 | src/cpu/cvm0146/system_cvm0146.c、src/lib/sys/sys_cvm0146.c、src/drivers/time_cm4.c；scripts/tests/test_startup_clock.py、test_systick_startup.py、test_raw_tick.py H/T | 实际冷启动组合、硬故障现场、时间长停/低功耗前后重建、资源和 WCET 待测 |
| Reset、WDG、健康监督 | src/drivers/wdg/、ulp/wdg.h；既有 EVB reset 精确组合；[RST01](../03-框架设计/驱动层/复位快照设计.md) 只读快照独立 A2 启用，H/T；Host startup/运行测试，A2 局部实 | 新 RST01 实板、正常 POR、旧责任隔离仍待验；真实 WDG 窗口/外部 WDG、故障留存/ECC、健康与恢复；不要默认全复位 |
| GPIO、输入、扩展芯片 | src/drivers/gpio/ 含 CVM 与 PCA955x 等实现，Host 和局部台架 | PinMux/别名唯一归属、真实扩展器件及影子失败、业务消抖和模拟滤波；无 PCA9555 实物不声称通过 |
| ADC/PDB/DMA、PWM/MFT | src/drivers/adc、pwm；EVB POT/VBAT、RGB PWM、产品采样观察；H/T、局部实 | Vref、电流 CS/外部多路开关、真实标定及采样时刻、PWM 故障和多通道控制、输入捕获 |
| UART2、Console、Shell | src/drivers/uart、console；A2 第二镜像 UART 真实恢复，src/lib/uv5/redirect.c 已有 | UART init/ORE/满队错误观察和无 Console 的故障出口；CLI 只能辅助验证 |
| SPI、I²C、具体外部器件 | src/drivers/spi/i2c；EVB EEPROM/LIS3DH 资源，部分历史台架 | 业务所需器件、失败/超时与读写副作用、实际物理总线；芯片驱动不能只存在文件 |
| Classic CAN Driver / CanTrcv | 4 个 canN_cvm0146.c 保留、具体收发器实现，C1/C2 H/T，普通 CAN0/1 局部实 | 无 ACK、取消、旧硬件邮箱、真实收发器状态/停用/唤醒；CAN2/3 无连接验证 |
| CanIf / CanBuf | src/mid/canif，CB1–4 队列/路由与异常软件专项；标准原子已评审，普通路径局部实 | 软件 accepted≠实际完成，硬件边界与真实异常不可从软件测试推断 |
| CanSM / ComM / 受管通道 | A0/A1 H/T；A2 拒绝路径真实观察 | 正常 POR 开 FULL、旧硬件责任、逐路物理停止/恢复尚未验，见 §6 |
| CanNm | B V3 设计双审：有限 Repeat、Ready/Prepare、RX deadline、真实请求、许可、epoch、队列责任 | 未实现/Host/目标/实板；不能将 logical BUS_SLEEP 等同低功耗 |
| DbcComm、DBC codec、RTE/生成绑定 | tools/can_dbc_tools、src/mid/dbc、三个产品绑定；R0/R1 H/T，Demo 实际示例 | 继续优化配置工具前先证数据所有权、TX 独立/完整策略和 NM/UDS/DBC 路由冲突，不改业务以美化代码 |
| ISO-TP/UDS | src/mid/isotp、uds、TP1 检查及 EVB 基本集成，H/T | N_* 时钟与真实 TX confirmation、P2/P2*/S3、响应中止、诊断保持、具体服务/权限由产品需求；无完整标准通过声明 |
| DTC / 故障管理 | 现 UDS 服务和一些产品诊断字段，存在 | DTC 判定/确认/恢复、冻结数据、持久化/清除、授权；真实产品触发后最小建设 |
| Flash/FEE/NVM / CRC | src/drivers/flash、src/mid/nvm/fee；D01–D05 Host与目标故障注入 | 实板掉电、实际某次损坏和介质寿命未证；D06 HW/AUTO CRC 使用前重开；软件 CRC / metadata 同样须分层证据 |
| 电源、Wakeup、低功耗 | SDK power/RTC；sys_halt 当前 WFI 浅睡 | 真实 KL30/MCU 供电、独立功能许可、唤醒源验证、真实电流、整机停止与恢复；需网络、NVM和输出安全证据 |
| LIN / J1939 / Bootloader AB | 旧 LIN 相关路径、SDK 原语、规划 | 当前不属承诺的活跃交付；真实产品需求再建设和审查，不宣称完整协议或升级 |
| APP、板级产品 / 交付 | 3 套 CVM 演示，真实可运行部分与 Host/构建资产 | 需要客户原理图、矩阵、负载/供电、量测和保护要求；实物按产品验收、版本/回退可复现 |

这张矩阵不是创建模块清单；选真实产品需求补齐，不为缺少名词增加层。高边/低边、扩展 IO、ADC CS、多路监测、唤醒、电源等按真实器件和共享资源设计，然后由 APP 明确掉压、过压、诊断、失效时的输出行为。

## 6. A0—D 当前证据边界

- [A0 CanIf 受管通道验收](../07-评审与验证/通信验收/A0-CanIf受管通道验收.md)：软件、Host、目标构建通过；非实板受管运行或物理停止证据。
- [A1 CanSM/ComM 受管直通验收](../07-评审与验证/通信验收/A1-CanSM-ComM受管直通验收.md)：Host/目标构建通过，无 NM 受管直通；实际首次启动、真实停用、旧邮箱隔离和唤醒待验证，不改变普通产品默认。
- [A2 CAN 启动与恢复验收](../07-评审与验证/通信验收/A2-CAN通道启动与恢复验收.md)：A2a/A2b 软件通过；第一镜像物理读回一致但 UART/CAN 静默，离线确认 ARM stdio 半主机 BKPT；仅启用现有 CONFIG_IAR_REDIRECT 复用 redirect.c 的第二镜像实际 UART 恢复，300 秒采集两路 recent=0x0808（FLS_INITIAL|PIN）、UNPROVEN、FAULT/CLOSED，CAN 无业务。用户已确认直接 LDO 供电并执行上电，未得 MCU rail 波形或 recent POR；异常拒绝观察成立，正常 POR 开 FULL、A2c 物理停/恢复、真实旧邮箱隔离均未验。
- B CanNm V3 设计：双审设计，未实现、未运行 B Host、未目标构建、未板测。B 组合不是 A2 专版自动得到的硬件资格。
- A2 reset snapshot 设计候选：后续可按需增加只读 recent/sticky 快照，S1/S2 不实施；sticky 本身不等于本次 POR，现有冷启动资格不接受 FLS+PIN，任何 clear/marker/物理试验另审批及独立证据。
- 后续 C/D 诊断保持及整机电源/低功耗设计，不能跳过 A2/B 的通信边界。G0 正式 [网络管理系统设计](../02-系统设计/UFM通信与网络管理系统设计.md) 仍作为系统合同：ComM real requested/allowed、CanSM actual/epoch、CanNm 逻辑阶段不同；Ready 停新业务但保留接收，Prepare RX_ONLY，故障 sticky 优先，最终停用独占并复查 RX/wake/request/在途事实；逻辑 BUS_SLEEP 不等于物理睡眠。

## 7. 唯一平台配置和入口合同

当前活动 Kconfig 已固定 CVM0146/CM4/UV5、任务仅保留三个并默认 CVM0146 EVB，defconfig 采用现有 EVB 预设；目标产物默认 HEX。旧平台不再是正常交付选项，S0–S2 验收时历史目录与源码保留于原位置；后续按第 9 节逐模块收口。实际 Make/Python/Keil 工程准入必须与该选择一致，详细构建负例及历史索引属于开发交付设计及 07 验收。

| 维度 | 平台验收合同 |
|---|---|
| CPU/core | 仅 CONFIG_CPU_CVM0146=y 和 CONFIG_CORE_CM4=y，拒其他/混合选项 |
| 目标工具链 | 仅 CONFIG_UV5=y 且实际模板 uAC6=1；拒 IAR/GCC target、多选或缺失。CONFIG_IAR_REDIRECT 只是当前 Keil stdout 重定向的历史命名，必须保留真正使用机制 |
| 产品 | 恰一 CONFIG_TASK_CVM0146_EVB / CONFIG_TASK_TURN_LAMP / CONFIG_TASK_EVB_BODY_DEMO；managed/cold_probe 是测试变体，不是新 task 或普通默认 |
| 默认 | Kconfig/defconfig 回归 CVM0146 EVB；现五 preset 皆 HEX。用户显式选择产品，.config 缺失时普通 prj 提示选择/生成，不默默覆盖当前目录或打开试验变体 |
| 验证 | Kconfig 把活跃选择收敛；Python cfg/check 与 Make early gate 拒非法旧 preset、手工旧 CPU/task、复选、重复键、配置头不一致等。拒非法选择前不覆盖现有 .config/头/工程；正常选中者从真实构建入口测试 |
| 专项限制 | 不削弱现 A2 对 managed/UART2/console/redirect、4000ms WDG、额外驱动和 Shell 拒绝的约束，不把冷探针改成普通产品默认 |

实际准入使用共同平台校验与正常工程生成入口，不开辟绕行路径。历史源码/模板索引记录非活跃支持与归档状态；编译选择和目录保留是两回事，实际旧源清理须按模块通过独立验收与依赖核查。平台收口不改变 SDK/reg、生成器算法、业务运行期行为或产品 gate。

### 7.1 每份配置事实归属

| 唯一来源 | 职责 |
|---|---|
| Kconfig + 被选 preset | 产品、唯一 MCU/编译器、模块选择、内存和队列容量 |
| 板级 C/受控资源描述 | 实物接线、引脚复用、极性、ADC 资源、芯片实例及安全初态 |
| DBC | wire ID、IDE、DLC、位布局、字节序、符号、scale/offset、枚举/单位、已有周期 |
| 产品通信配置 | 逻辑网络与实际端口、节点、方向、超时和显式覆盖，诊断/NM 端点与冲突 |
| 应用类型/绑定 | 类型、组关系、单位及必要数据交接，从 DBC/设备到应用或反向静态映射 |
| 手写 C | 业务仲裁、授权/保护、实际器件操作、恢复及休眠条件 |
| Python/Make/generated | 校验和派生、工程及清单，不另存一份业务策略、不从文件名猜物理口 |

DBC 可产生 CanIf 路由/过滤候选和 CAN 接收需求的部分，但必须与真实通信策略/板资源/诊断/NM 校验后才能形成配置；不能仅靠 DBC 决定实际引脚/邮箱/唤醒策略。本轮不改生成器策略，不把产品绑定放回公共全局表。

## 8. 目录、工程质量与资源

```text
ufm/
├ configs/                      活跃 5 个 CVM 预设；历史预设仍保留
├ src/cpu/cvm0146/              唯一活跃目标，原厂 SDK/reg
├ src/boards/cvm0146_evb/       板级物理资源
├ src/drivers/                  MCU 外设 + 具体器件
├ src/include/ulp/              自有公共接口
├ src/lib/                      系统与基础服务、Keil 重定向
├ src/mid/                      通信、诊断、存储
├ src/tasks/cvm0146_evb/        现有 EVB 产品
├ project/turn_lamp/
├ project/evb_body_demo/        独立产品入口/config/generated/tests
├ scripts/                     正常配置/生成/验证/交付
├ tools/can_dbc_tools/          DBC 生成与绑定
├ templates/cvm0146-uv5/        唯一活跃目标模板
├ docs/01–07/                  正式设计、规范和验收
└ 本地验证目录（非发布）   原始验证证据
```

这是活跃职责树，不是删除清单。旧平台、任务、目录和 SDK 的归档与清理按当前模块独立执行；不因索引归类直接搬移或删除文件。新产品不因“分层”强制新建十余层目录。

- 代码依据 [coding.md](../04-工程规范/coding.md)：英文简洁 Doxygen、作者 binbina / qingbinjia@qq.com；宏后说明；复杂调用/状态机/帧布局用图及双语关键注释。禁止三目，减少连续布尔判断、具名状态/唯一 owner。SDK/reg 原则原厂，任何最小补丁先解释原厂理由、证明上层不可解、用户批准再单独追踪；S1/S2 不碰。
- 文档依据 [docs.md](../04-工程规范/docs.md)：01/02/04/07 是确认基线；03 旧文档不能替本轮设计，新合同获批后按职责写图、正常走查、接口/失败与证据。追加验收不覆盖历史事实。候选 outputs 不混进 build。
- 资源和时限：每个改动提供 MAP/固件、静态资源、实际执行预算/条件，未测留待。实际各版 Code/RO/RW/ZI 与镜像指纹归对应 07 验收记录；MAP 静态结果不代表其他产品、WCET 或实际栈峰值。平台收口不是运行功能变化，应比较旧活跃预设、源输入、HEX/MAP。
- 双审闭环：缺陷→复现→最小修复→功能/规范独立审查→Host/目标→按实际台架能力验证→记录。模块通过后执行对应旧平台归档/清理和再回归，再按问题及类型分单元提交并按已确认流程推送 GitHub；总体设计本身不授权额外 SDK/reg 修改、烧录或硬件操作。

## 9. S0–S3 阶段门与底层到应用路线

```mermaid
flowchart LR
    S0["S0 当前基线与证据"] --> G["共同验收门"]
    S1["S1 唯一目标及总体架构"] --> G
    S2["S2 实际构建配置收口"] --> G
    G --> S3["S3 逐模块整改"]
    S3 --> V["Host → 实际目标构建 → 独立台架"]
```

| 阶段 | 退出验收 |
|---|---|
| S0 | 实际源版本及工作树、五 preset、当前 build/config、CVM SDK/reg 指纹冻结；已有 Host/目标/A2 局部实板证据溯源，未证项明确保留 |
| S1 | 唯一 CVM+AC6 交付范围、Host C99、三产品/五预设、职责/依赖、能力矩阵、A2/B 证据边界、S3先后关系，完成两个独立设计评审；不实施代码 |
| S2 | defconfig、核心/task/toolchain Kconfig、prj.py cfg/check 与 Make early gate 收敛；非法旧路径可拒且无错误覆盖，历史索引保留，实际认可五 preset 能配置/生成、目标 AC6 编译及 Host 回归，活跃 .config/build 与 SDK/reg 保持基线；不变更运行逻辑 |
| 共同门 | S0 输入冻结与 S2 构建对应，S1 双独立设计签核，S2 功能/规范双审与负例/真实目标回归均满足。已通过软件与构建入口验收，证据见 [S0–S2 专项](../07-评审与验证/平台收缩验收/S0-S2-CVM0146单平台验收.md)。 |

S3 从 S3.0 合同对齐开始，按以下依赖次序评审推进，不因编号引入无需求模块；用户可动态调整，但先列准入、再实施。以下为总体依赖，不维护第二份排期；本公开候选包含 S3.1 RST01 及 CLK01 已验的各自软件、目标或生成等价证据，S3 的详细排期及逐模块清理状态按相应阶段更新[后续工作执行基线](../06-开发与交付/UFM后续工作执行基线.md)。

| 顺序 | 对应问题与阶段门 |
|---|---|
| S3.1 基础运行 | 早期 reset snapshot 与固定生产时钟配置已完成相应软件/目标及洁净验证；下一项为 TIME/IRQ 预研和设计，随后再推进启动与 WDG/故障事实。A2 正常 POR 未验证，保持 0x0808 关门；读历史证据与独立物理验证另审，禁止自动清或扩大白名单。优先保留已验证基础能力。 |
| S3.2 驱动、板级、实际芯片 | 按 CVM 外设、实际板资源检查 GPIO、ADC、PWM、UART、I²C/SPI、CAN、Flash/CRC 等缺陷与共享 owner；有真实产品再加器件与关键功能，原 CAN 文件组织保留；Host、实际板分层验收。 |
| S3.3 存储 | 延续 D01–D05 数据完整性证据，确认写入完成、读回、异常介质/GC，实板掉电风险另批准；HW/AUTO CRC 首用前重开 D06。 |
| S3.4 通信 | 保持现有已审 CAN Driver、CanIf、CanTrcv、ISO-TP/UDS，对明确缺陷修正；受管 CanSM/ComM→A2 正常资格和硬件交接→B CanNm 按 V3，不能绕板验证门；再按产品 C 诊断保持、D 电源/唤醒。 |
| S3.5 配置与信号 | 现有三产品和 Demo 作回归，先确定数据 owner、TX 快照/独立发布、失效、NM/UDS/DBC 冲突，再优化配置工具及生成代码；APP 策略不因线路重排变化。 |
| S3.6 产品、完整交付 | 根据真实 BCM/IDM 原理图、矩阵/诊断/功能需求补输入、输出芯片、保护、DTC、供电、唤醒以及量化验收；LIN/J1939/Bootloader 按产品优先级单独设计，最后固件、源、建议、证据和回退可复现。 |

每个模块整改验收后，先检查当前五预置、其他模块和外部交付依赖，建立可回退归档，再清理该模块确认不再使用的旧平台源码及条件；清理后重新回归。取消集中 S4 物理清理阶段。SDK/reg 即使涉及旧平台原厂文件也未经同意不得改动或删除。

独立模块可并行分析/Host；真实 EVB、J-Link、Kvaser 与串口只有一套，实板测试必须独占分时并取得当时具体授权。总体政策不授予额外硬件操作，不要求重复盲断电。

## 10. 实际依据及后续正式文档入口

- [平台总体建设目标](../01-总体设计/UFM平台总体建设目标与设计原则.md) §1–3/5–6、[EVB试点目标](../01-总体设计/EVB试点与阶段目标.md)：保留产品复用目标，将原「CVM0146 为起点」收敛为唯一当前交付目标；不是永久拒绝新需求。
- [系统总体架构](../02-系统设计/UFM系统总体架构设计.md)、[软件分层](../02-系统设计/UFM软件分层与模块接口规范.md)、[工程目录](../02-系统设计/UFM工程组织与目录设计.md)、[基础运行](../02-系统设计/UFM基础运行环境设计.md)、[硬件设备](../02-系统设计/UFM硬件驱动及设备设计.md)：保留责任、真实走查、单一 owner。
- [通信框架](../02-系统设计/UFM通信框架详细设计.md)、[通信网管](../02-系统设计/UFM通信与网络管理系统设计.md)、[信号与 RTE](../02-系统设计/UFM信号层与RTE详细设计.md)、[配置与生成](../02-系统设计/UFM配置工具与代码生成详细设计.md)、[验证交付](../02-系统设计/UFM测试验证与产品交付设计.md)：实际合同发生变化后才更新正式设计，不把规划写成验收。
- 实际源码：Makefile detect_config/prj；src/cpu/Kconfig；src/Kconfig.build；src/tasks/Kconfig；defconfig；scripts/prj.py；scripts/tkconfig/cfgc.py；src/Makefile；src/cpu/cvm0146/Makefile；templates/cvm0146-uv5/；src/mid/dbc/Makefile；project/evb_body_demo/main.c、comm.c、board_io.c、refresh_keil.py 与 tests/run_host.py。实际版本与镜像指纹、A2 修正版目标证据和其他专项结果归 docs/07；完整输入由冻结基线对齐。
