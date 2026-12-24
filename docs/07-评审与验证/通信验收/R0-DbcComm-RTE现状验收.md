# R0：DbcComm、RTE 与配置生成现状验收

日期：2026-12-24。对应[DbcComm/RTE 增量设计](../../03-框架设计/通信层/DbcComm-RTE设计.md)。**R0 只冻结当前实现、核实数据所有权并复现待确认行为，不是 R1 整改完成报告。** 三组技术证据与本轮正式文档已双审通过；不新增实板或生产行为结论。

## 1. 冻结范围与证据级别

| 项目 | 实际范围／结果 | 结论限制 |
|---|---|---|
| Git 提取 | 457047e496525134f54b1e3e666f63b4359ab4bf，6186项，输入清单 SHA256 484e15ab32044a42f6cdfd4feed1bca6c2fd9e60223c664cd5cbac0112800fb5 | live私有文档与生成注释不等于提交字节 |
| 数据所有权 | 97项输入稳定，94同HEAD、3个用户生成C注释差异；73行逐字段矩阵；9个真实代码Host场景断言通过 | 非R1修复、非CAN线上成功 |
| 配置来源 | 四个项目25帧，81项输入稳定、九组只读内存突变 | 新CanIf/filter生成器未实施 |
| 冻结提交回归 | Host43/43、DBC36/36，退出0 | 非全部live生成字节一致 |
| 生成输出 | EVB20/20、TL16/16，独立render与冻结Git逐字相同；inspect/validate/clean/fresh/check均成功 | 非整批事务或19报文所有编码穷举 |
| 资源 | 现有真实EVB/TL MAP + 独立Cortex-M4 ArmClang类型布局 | 本轮不重新Keil、不烧录，无新增运行时间或栈水位结论 |

冻结提交相对上一轮完整目标构建的输入仅16篇文档不同，全部118/81个实际编译C/ASM输入逐字相同；复用当时已验的实际目标MAP/HEX，不重复运行Keil。EVB HEX ac722133949cc3d360b37b39b9be968ee714da80308a0e768592bead52b08a62；TL HEX 598e38fe9ce7059d5722e10e0cf6219cb9f98c7dcd446baf6af565899a6c6379。SDK/reg 142项、原build 40项、冻结输入、Git HEAD/index/origin均未由本阶段改变。

现有DBC36用例包括 `test_matrix_swap.py:52–86,92–100,108–121` 两独立线布局golden ON/OFF/INVALID/heartbeat、错误ID/短DLC/超时199→200ms及恢复；`test_tool.py:320–335` TL raw单位、边界与严格生成，380起EVB真实生成件运行C测试；`test_dbc_comm.py` 缩放、提交与重试，另有 `test_evb_reset_reason.py` 和 `test_product_b.py`。实际复跑通过，不声称覆盖所有19报文全部字段、状态组合；R1须增加针对本轮风险的用例。

三份TL live源 `dbc_binding_can0.c`、`dbc_bindings.c`、`dbc_generated_can0.c` 有用户手工注释，去注释token等价但严格check退出1。提交基线36/36与live差异分别保留；不降低断言、不覆盖用户注释。R1经批准把有价值的调用图/Doxygen迁模板，再要求同一严格检查全绿。

## 2. 数据所有权实际清点

~~~text
TurnLamp：2 TX / 9线字段 → 9绑定，9有手写生产者

EVB：17报文 / 85线字段
  TX 11报文 / 55字段
      ├─40绑定 ─┬─21有直接手写写者
      │         └─19无现手写写调用
      └─15未绑 ─┬─周期3
                 └─事件12
  RX 6报文 / 30字段 → 20绑定、10未绑定
      本轮深审EvbActuatorCmd的9字段
          7绑定 ─┬─6有APP读取者
                  └─1 CmdCounter无APP读取者
          2未绑定：CmdChecksum / ControlMode
~~~

73行只覆盖TL9 TX + EVB55 TX + ActuatorCmd9 RX；其他EVB RX仅配置来源清点，不是逐业务读写审查。绑定及生成接口存在，不等于有人写、值有效或设备确实采样。

### 2.1 TurnLamp现有写者

| 报文及字段 | 实际来源 | 语义边界 |
|---|---|---|
| CAN0 0x182 / 100ms：LeftStatus、RightStatus、TurnMode | lamp_signals.c:20–23，当前业务状态/模式 | 非灯实际物理反馈 |
| 同报文 LeftOutput/RightOutput | HSD channel on；write_fault=false才表示最后确认命令 | write_fault=true时可残留历史或初始值，无确认；非真实电流或负载反馈 |
| 同报文 LeftDiagValid/RightDiagValid | lamp_diagnosed 当前诊断结果 | 诊断有效性与输出电平不同 |
| CAN0 0x183 / 50ms：LeftVoltage/RightVoltage | lamp_signals.c:6–10,28–30，模拟设备样本mV，无效或>5000mV→65535 | 0xFFFF明确合法不可用编码；DBC比例0.001V，APP单位mV |

正常main先publish再Tx。`app_signal_write_*` 更新独立valid与值；`rte_prepare` 读取值并核编码范围，但不读写入valid位。当前binding从原全局raw起步、覆盖已绑定字段、打包后写回raw。因此raw表示最近打包值，非软件受理、非硬件完成。raw是否保留须核真正消费者和收益。

### 2.2 EVB TX：不能假填缺少的业务数据

| 报文 | 已找到手写来源 | 待确认 |
|---|---|---|
| CAN0 0x180 ActuatorState /20ms | evb_io.c:185–203 GPIO写后读引脚，失败状态/故障，duty保旧；StateCounter按时间步进 | StateChecksum未绑定，无算法证据；counter非发送确认 |
| CAN0 0x181 LoadCurrent /50ms | CurrentValidity=NOSENSOR | 3电流值及CurrentCounter已绑无写者；默认0不是测量 |
| CAN0 0x1A000021X DiagResponse /事件 | 无生产/触发证据 | 4字段未绑，是扩展DBC业务，不是UDS |
| CAN0 0x1A0 FaultRecord /事件 | 无生产/触发 | 5字段未绑，须定义事件来源 |
| CAN1 0x200 DigitalInputs /50ms | S2/S3有真实写者 | S4/AnyButton已绑无RTE写者，InputCounter未绑 |
| CAN1 0x201 LedStatus /100ms | RgbRedPct、RgbMode，PWM接受及失败分支 | 3个LedOn及Green/BluePct已绑无写者 |
| CAN1 0x210 AnalogInputs /100ms | POT1可独立更新；POT2/Voltage仅group_valid同步、AnalogValid明确 | AnalogCounter未绑；保留模拟组降级 |
| CAN1 0x220 Acceleration /20ms | 5项已绑定却无当前手写发布；默认AccelValid=INVALID | 有传感器/Shell测试不等于实际业务已采样 |
| CAN1 0x230 ButtonEvent /事件 | 无生产/触发 | 3字段未绑 |
| CAN1 0x250 Heartbeat /1000ms | Alive按时间步进；OperatingMode=NORMAL、ComReady=VALID为当前硬编码APP策略 | FaultLatched已绑无写者，非综合系统健康 |
| CAN1 0x18FF0030X Uptime /500ms | UptimeMs、实际evb_reset_reason写ResetReason | BootCount/BuildNumber已绑无写者，不猜持久化及版本规则 |

X表示扩展帧。三未绑周期字段 + 三事件12未绑字段=15；另19个已绑但无现手写写调用。生成catalog仍暴露raw读写，因此静态扫描不足以绝对排除其他产品/外部调试器。当前不自动停报、不虚构owner、不扩大事件功能；具体计数/校验的算法与承诺时点、合法默认值需产品审批。

### 2.3 一个RX组：EvbActuatorCmd

CAN0 0x100 / DLC8 / timeout200ms。

~~~text
CanIf合法数据帧+实际接收时标
 -> DbcComm按ID+IDE；拒RTR/超龄
 -> binding局部unpack，九线字段范围检查
      拒收：保留旧raw/时间/组状态
      接受：保存raw，onAccepted(received_ms)
 -> RTE七已绑业务量 + 组valid/generation/updated_ms
 -> APP权限、闪烁判断、每路请求与本地S2
~~~

六业务字段有APP读者（三路请求、OutputsEnabled、BlinkPeriodMs、BlinkOnMs）。CmdCounter绑定却无reader；CmdChecksum/ControlMode未绑，仅做线值范围校验，不能称算法或模式策略已实现。后续先定ignore/业务/校验owner。

合法Load0Request=3(INVALID)仍是新帧，组freshness可true，有授权的Load1 ON仍可执行；APP对该路default OFF。非法DLC/身份/范围/超龄拒收不续时。当前产品门面重init先EnableRx(false)；裸DbcComm_Init只重置内部状态，不通知RTE，不当作产品热初始化已出现故障。

## 3. 九个TurnLamp现行为Host复现

实际编译 `lamp_signals.c`、codec、binding、RTE及DbcComm；GCC C99，模拟仅设备输入和软件提交，真实pack/unpack，无SDK、Kvaser/J-Link或实板。以下九个断言均通过，证明现行为而非整改/线上ACK。

| 场景 | 真实断言 |
|---|---|
| 未发布 | mask000，七状态全0，两电压65535；两报文仍软件受理 |
| 部分发布 | mask001，仅左状态1，其余缺值仍受理 |
| 完整发布、右传感器无效 | mask1FF，电压[4321,65535] |
| 左超量程5001mV | [65535,1000]，另一有效路保持 |
| 发布后左通道NULL | 提前返回、mask1FF，之前状态和电压仍pack |
| 发布后右通道NULL | 同上 |
| 首次发布前通道NULL | mask000，默认报文仍受理 |
| 注入非法mode=9 | 对应write拒绝、旧mode保持，其他字段刷新且仍能pack；不声称真实turn_mode()会返回9 |
| 直接写output=2 | write返回true、valid仍true；真实pack范围拦截不submit（正确保护） |

前八项不是均已知缺陷：正常main先发布，0xFFFF合法，旧值与默认值是否可以发送在R0时需产品合同；随后用户已决定保留其现行为（见第6节）。现 `lamp_signals_publish` 任一通道NULL即提前返回、忽略逐项write返回，不能据九valid认定同轮事务。R1针对未/部分发布、设备缺失、拒绝写、非法编码和真实质量，不为了删20B存储另造缓存。

## 4. 配置来源和工具真实边界

| 样本 | DBC帧数/生成文件数 | 路由及资源 |
|---|---|---|
| CVM0146 EVB | 17/20；CAN0四RX四TX、CAN1两RX七TX | CAN0诊断STD DATA 7E0/7DF先匹配，7E8是TX；两路DBC通配data+每口fence |
| TurnLamp | 2/16，全CAN0 TX | 无应用RX route，产品显式启用TX；硬件初始广收 |
| Product B | 2/16，输出原不存在，check16需生成 | Host替身端口[3,0]、CAN3 DBC与CAN0诊断，非实际CAN3板 |
| Bench示例 | 4/11，CAN0/1各100S RX、180S TX | 非EVB产品业务矩阵、TX周期0、无model |

EVB四个driver可编译不表示均必需，现required mask=0x3，TL=1。Kconfig决定编译与队列；板级代码决定500kbit/s、PinMux、时钟、收发器，非DBC推定。原厂RAM容量与当前UFM每口16RX+16TX不同；MB0默认广收、MB1–15候选过滤资源、MB16–31 TX。理论精确需求CAN0 6条（4业务+2诊断）、CAN1 2条，不证明真实吞吐/延迟。TL TX-only不等同硬件禁止RX；count0/NULL filter恢复全收。后续获批候选必须在CanIf安装RX回调之前配置，硬件掩码不替代软件ID/IDE/RTR/DLC验校。

### 4.1 九组只读内存突变给出的门槛

- timeout0关闭自动超时；period0关闭周期发送，保留主动事件请求。二者均可配置；错误报文名、重复channel、保留STD ID、绑定direction反向或关闭仍有绑定拒绝。
- 无映射EvbDiagRequest强制TX仍接受，未知baud0/hoh999/kconfig_can_enabled=false被忽略；不能据此声称板级配置合法。R4应明确产品合法override与跨来源检查。
- 当前project.py纯数字ID去重、保留ID只STD列表；实际RX精确ID+IDE、TX由generated pack填身份。全链生成命名/路由/TX/业务未验前坚持保守限制。mask区间交叠需反例而非虚称现已识别。
- 若把每口DBC通配route拆多条且各设fence，现enable按node运行可能提前返回，部分fence未arm，旧帧可误放。保留口内共享fence或先评审启用合同。TX-only未来port无DBC RX route，不能只靠遍历route开启TX；当前TL显式启用已正确。

### 4.2 当前生成能力

`project.py` Plan关联DBC/节点/方向/周期/超时；inspect只plan.rows，validate实际render才核binding/model。现已生成codec、binding、facade、可选comm_signals及RTE类型/存储/适配和Makefile；未生成CAN cfg/CanIf cfg、无统一板级schema、TL generated/ulp/config.h非DBC产物。

现generator先render并核路径/marker/stale，逐文件同目录tmp+os.replace及删除。单文件原子不是全批事务。R5才模拟第N个I/O失败、删除失败、崩溃，旧整套恢复或构建拒绝混合，不在R0改造。

## 5. 实际资源基线（Cortex-M4）

复用已验目标真实MAP；独立ArmClang布局探针使用同short-enum/wchar选项，未链接实际固件。共同 `sizeof(DbcComm)=36`、RX/TX状态各8B，RX info24B、TX info12B，app_signal_status_t=12B。

| 资源 | EVB | TurnLamp |
|---|---:|---:|
| RTE业务值 | 165B/60值 | 11B/9值 |
| RX共享完整状态 | 60B/5组 | 0 |
| 每信号完整状态 | 408B/34项 | 0 |
| 仅valid状态 | 6B/6项 | 9B/9项 |
| 对齐填充 | 17B | 0 |
| rte_store_t | 656B | 20B |
| app_signals.o RAM（含now 4B） | 660B | 24B |
| DbcComm实例/message状态 | 72B/136B | 36B/16B |
| raw全局报文/计数 | 124B/48B | 11B/0B |
| 已链接DBC/RTE对象Code/RO/RW/ZI | 17844/486/72/968 | 3422/72/36/51 |
| 对象ROM记账/静态RAM | 18402B/1040B | 3530B/87B |

是未压缩的链接对象统计，不是整固件映像大小，RO/RW记账不等于业务缓冲。栈内局部快照、ISR/前台执行时间及产品预算未测。两产品虽编译 `comm_signals.o`，却已被链接剪裁；`src/mid/dbc/comm_service.c:62,86,102` 确实引用其catalog，但该服务未编入两产品。第二次独立资源审查校正词边界，发现EVB comm_cmd.c:49/51/59/60/67/68的六处raw计数引用仅处于未启用的DBC Bench条件（CONFIG_EVB_RTE!=1；现为1）。两产品布局及实际MAP数值逐项不变，现有MAP/AXF/HEX六项核对一致。删除catalog当前目标链接收益0，不能把未链接section算成节约。仍需兼容消费者确认；R0无资源改动。

## 6. R1决策：仅优化生成绑定，保留现有发送策略

**2026-12-24 用户明确选择：先保留现有策略，仅优化生成绑定。** 本轮不修改0x182/0x183的发送、异常降级、旧值或默认值处理、合法无效码和现有业务行为。只优化生成绑定及必要的模板维护，验证每项现行为与R0相同；不改APP/DbcComm策略。以下保留R0期间曾提出但本轮未采用的备选方案，供未来有明确产品需求时重新评审，不是R1实施要求。

- 未采用的备选0x182状态帧：七字段应来自同一轮完整ready、mode合法且通道数据可靠。TurnMode四个线码0..3均为合法业务模式（Off/Left/Right/Hazard），没有Unknown；Output为1 bit同样没有Unknown。缺通道、首次/部分发布或一次写入拒绝时，建议跳过该次状态帧，避免报旧/默认值为新结果。业务明确的LampStatus=Invalid/DiagValid=false仍属合法状态。ADC不可用与GPIO write_fault不同：write_fault可由启动未确认命令或本次写失败引起，on可能只是历史或初始化值，并非现已确认的命令，更非实际物理反馈。此时究竟抑制本次，还是明确标Invalid并约束接收者不得解释历史Output为当前状态，本轮不采用上述异常处置变化，维持原合同。
- 未采用的备选0x183电压帧：两个源独立质量，未采样、无效或超量程一侧用0xFFFF，另一正常仍发，两侧均FFFF也可发。5001..65534为保留码而非合法测量；直接raw输入非法编码应拒绝；本轮只保留现有范围校验及0xFFFF合法语义，不增加新的ready/质量门禁。
- 先确认raw catalog外部调试/兼容读者，再比较保留或具名直读；R1仅在冻结基线golden字节、九场景现行为、原busy/offline/reinit均保持后验收生成优化。模板注释迁回遵循用户批准范围；严格check不降门槛。本篇不预写R1结果。
- R2仅EVB局部RX组、R3未知owner/事件、R4/R5生成及板级门槛、R6收口都待单独评审。不要猜内部checksum/counter或虚构真实传感器。诊断与SDK/reg及台架按既有边界。

## 附录：可复核原始证据标识

下列为逻辑文件名与SHA256，原始归档受控留存，不公开本机绝对路径、原始私有记录或设备信息。

| 证据 | SHA256 |
|---|---|
| owner 13项清单 | 5e0e43ad7e36026ee6200d55df9d996c239fea9106198e8e13fa6f0ae9289860 |
| owner REPORT.md | 560c30e153c339ba2e9fc7e08bbc7df23c98f61de2ddc47afd210d1fabdc2bf0 |
| owner_matrix.json | 0b5738176beb9118ea34a2ffafab13acbc51c767ea46e446904c3b9c29c1b65a |
| 配置 REPORT.zh-CN.md | 49d083698ced8019d8d33c5788fb0690bd886d1fde618c48065626c980aff39f |
| config-plan-audit.json | 60846fd83c8112c682f6575525972725906f2bc10edef184260001c83fb397ef |
| verify_plan.py | e14bc371f9fbfd35097cc2d31d3409243567323ba52b573ea211ccfaf20765d6 |
| 基线 REPORT.zh-CN.md | f8c6f767bcecf22cde0d5dd701cd63c3fa04a288d88cf8d2778c7954d873c0a7 |
| 基线86项清单（原始保留） | 2bde49be9ee40e9943864daee5e02da6ccaba9417c2cc5cf45c3cc7790b86fc4 |
| 基线 REPORT-v2.zh-CN.md（资源引用复核版） | f7df9f49b9d656df151fb16d97cb6e7b315e6f29b34381b7264280d41bebee4d |
| 基线108项清单（含原86项） | 4bcc28ce29aea8f1e6afc84da4f78f9da05bdecd380e13e5091c2733a403693b |
| resource-correction-v2.json | 029b7146e4877f65a70bc0c6da827b30cae3b517975d4696f9a00c8bfe72d6c2 |
| resource-result.json（v2） | 02889e749e9144d9b2a137a751cd5c59c8fce659e3a0dd46fa8a779d4e7d8f59 |
| final-regression.json | e7a31cfd447f3276c700367631af4e8d9693c5e48a122d5dd3f524de649e9d53 |
| golden-result.json | 58de83389a208b782e91dc42d9a86bab390d618c14092d3a2e43cfe13a2f5da2 |
| resource-result.json | 42dde7eb7ade16a4c1366a5ab02495671cc48a2ba17481f6ca3b99dda0956c60 |

Python3.12.10、cantools45.3.1、Jinja2 3.1.6；39项实际生成输入 SHA256/CRC归档。GCC C99 Host；ArmClang目标布局。未修改生产代码、SDK/reg、原build及设备。
