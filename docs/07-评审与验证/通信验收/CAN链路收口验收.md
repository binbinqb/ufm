# CAN 链路收口审查与准入（组合软件与普通产品周期TX窄项实板）

> 2026-12-24：组合软件证据冻结，普通TurnLamp周期TX及恢复窄项实板已双审；本篇不是全硬件资格报告。原厂 SDK/reg 不修改，不把阶段证据叠加成当前组合镜像的 PASS。证据按冻结版本分别记录。

## 1. 冻结范围与证据归属

基点为已完成断链代际候选2软件回归与 CAN0 派生探针短断链窄项实板的工作树；本轮组合冻结 6286 个输入，输入清单 SHA-256 `8d25c16e3774a82ec13b1626581cb56ab01bc50af04b2797b1961fc001f4587b`，与前一次 chain freeze 对照 25 个路径变化均归入单项工作，无未解释变化。历史 CB-3/CB-4 记录 §8/§10 的两次派生探针并非本次普通产品镜像。原厂 SDK/reg 142/142、原 build 40/40 文件前后逐字不变；Git HEAD 不变。普通构建、Host 与实板各按独立证据签收。回归期间用户另有编辑，最终 7 个冻结路径与当前主树字节不同，不回写用户修改。三项通信相关实际目标预处理词法一致，不把最新工作区直接宣称为本次冻结输入。

| 分组 | 实际变化及冻结入口 |
|---|---|
| R1 | TurnLamp 先校验 DBC 生成绑定，再发布 CanIf RX 回调，最后 enable TX；测试含正常、坏绑定、IRQ 安装失败并重试。R1.json a2be7b2c… |
| 原生 Keil | 正式 TurnLamp 项目补收发器编译组（两个源）；生成配置不变；无其他 XML 语义变化。Keil.json a5976ab1… |
| 公开合同 | 八份头/实现的责任、单位、所有权与模式边界注释；去注释后的词法与逻辑行一致。manifest.json f1352ab2… |
| CB-2.1 | RX 缓冲两份实现/声明和三份测试使用标准无锁原子；candidate.json 089526e1… |
| 四口 Driver 与 Shell | RX owner、过滤/读/flush 返值、TX flush 返值、格式化边界；调用图及规范；function.json 6e5680b2…，tests edfeeef5…，style bc190f70…，polish d24e6208… |

## 2. 实际链路与调用合同

板级提供静态控制器和收发器；Driver 处理物理邮箱、回调、错误状态；CanIf 负责每路静态整帧缓冲、路由和软件发送；DBC/RTE 与现有 ISO-TP/UDS（后续演进） 各自管理上层业务语义。没有管理器、额外线程、动态内存或给硬件帧承诺取消的新层。

```text
前台产品 -> 板级 init -> CanTrcv 请求 STANDBY -> Controller init/status -> NORMAL 请求
          -> DBC bind（仍禁用 TX） -> CanIf bind -> TX enable
RX IRQ -> Driver 内部 recv -> 已注册同步回调 -> CanIf RX push
前台 -> CanIf RX pop -> route -> product/DBC/diagnostic
前台 -> TX 队列 -> 每个非空端口批前状态同步 -> Driver 递交空 TX MB
        观察到断链代际变化：清本路当时尚留软件的待发；不触已经递交硬件的帧
```

Driver 四份独立静态对象。RX ISR 已注册时，它是邮箱接收 owner；公共 `recv`、RX0 poll、RX flush 及 filter 不允许并行接管。先显式撤回 RX callback 才能切换前台 owner；CanIf 托管口的 Shell init/recv/filter 被拒，观察只通过产品路由后的 observer。ISR 内同步错误回调在恢复原 IRQ mask 后通知，仍处于 ISR 上下文。回调借用局部帧或状态，不保存指针，不重入队列。

| 操作 | 可依赖的成功语义 | 失败及未承诺 |
|---|---|---|
| send | Driver 接手，已将请求写入可用邮箱 | 不等同发送成功、对端接收或业务完成 |
| RX poll | 无注册回调时前台独占取一帧 | 不可用、空或已由回调拥有均失败，输出不改 |
| RX flush/filter | 无注册 RX 回调且端口就绪，前台执行 | owner 冲突或未就绪报失败，无硬件操作 |
| TX flush | 只操作选择的合法槽；选中槽最终均可复用才返回成功（CODE 0/8） | 未初始化、越界或存在非可复用槽返回失败；已有 SDK Abort 等待仍可能无界，不承诺帧未上线 |
| status / CLEAR_ERR | 读取锁存事件与观察代际；清诊断仍保留代际 | ESR1 错误细节读清；Shell regs 仅调试、可能消费。事件合并不是物理次数 |
| CanIf TX | 普通帧保序；同键周期可替换；BUSY 保留队首 | 软件待发与硬件在途分离；快照之后故障仍有窗口 |
| Shell 格式化 | 合法 Classic 帧格式化到调用方 64B 或控制台 | 消息指针 NULL 或 DLC>8 时拒绝格式化，有输出缓冲则置空；不对非法 DLC 读越界数据 |

设计入口：[Driver](../../03-框架设计/驱动层/CAN驱动设计.md)、[CanIf](../../03-框架设计/通信层/canif.md)、[CanTrcv](../../03-框架设计/驱动层/CAN收发器设计.md)、[CanBuf](../../03-框架设计/通信层/CanBuf设计.md)。

### 2.1 CB-2.1：标准原子只在 RX SPSC

两个位置均为 `atomic_uint`，初始化必须在两端停止时完成；帧、时标槽保持普通存储，不在 TX 路径套原子。

```text
ISR producer                                 foreground consumer
load head relaxed                            load tail relaxed
load tail acquire                            load head acquire
next == tail -> reject new                   head == tail -> empty
write complete frame + timestamp             copy frame + timestamp + original slot
store head release ------------------------> paired acquire
paired acquire <---------------------------- store tail release
```

own-head/own-tail relaxed，因为各自唯一写者；相对端 acquire/release 配对，确保发布内容完整及归还后才复用槽。满保旧、空或 NULL 不改输出、N+1 sentinel、RX route fence 所需原始槽均保留。route snapshot 读 head acquire。编译门禁要求 `ATOMIC_INT_LOCK_FREE==2`，unsigned 与 atomic_uint 存储均 32bit，容量可表示；实际使用环境支持在现有 C99 模式使用标准原子接口，不改变全工程语言模式，不声称所有 C99 编译器天然支持。禁止用 volatile、IRQ 大锁、运行库原子回退或额外同步层替代此契约。

### 2.2 CanTrcv 与实际供电边界

TJA1042：STB=1 请求待机，STB=0 请求正常；无 SLEEP，待机仍可能有低功耗唤醒监测。TJA1043：EN/STB_N/可选 ERR_N，待机→休眠请求由保持期完成，wake 可以阻止真正入睡；60 µs 需要运行时基。UNKNOWN 后只从 cfg 恢复到待机。缓存仅最后成功模式请求；不作引脚回读或控制器健康证明。

EVB 代码绑定四路 TJA1042，目前 Kvaser 只接 CAN0/1；TJA1043 只有 Host GPIO 替身，不称已板测。STB 请求成功与实际引脚时序分开；实物精确 STB/TXD/EN/INH/ERR_N 需相应探点，不由 API 返回值推出。

## 3. 单项 Host 与目标证据

| 测试项 | 阶段已存在证据 | 本次组合结果 |
|---|---|---|
| CanTrcv cfg/set/get、非法转换、同模式、失败与UNKNOWN恢复；板级各口门控、回退 | scripts/tests/test_can_trcv.py、test_sys_runtime.py，真实实现接 GPIO/udelay 替身 | 纳入 scripts/tests 41/41；不重复计数 |
| 四 Driver 启动/邮箱/owner/filter/flush/RTR/错误回调、Shell | ownership-red 104项：80红+24对照；ownership-green 200/200（包含原96启动测试与104 ownership新增场景） | 200/200：25 场景 × 四口 × DEBUG 双开关；独立末次 polish 另跑 240/240（新增 Shell observer 与标准/扩展发送） |
| 四 Driver+CanIf短断链/读清回调 | 候选2同轮248/248=96启动+152集成；独立读清四口红转绿，代际和批前采样反向用例 | 152/152，同一真实 Driver/CanIf 集成；独立末审另复跑 152/152 |
| RX 标准原子 | 既有4项 CanIf 容量/路由/TX及6项 DBC fence/时间戳；专用双线程1/4/32容量，每场160000帧，3轮累计144万帧；错误编译门禁拒绝非lock-free/位宽不符 | 组合专项 2/2（负配置编译拒绝，三容量共480000帧），计入DBC回归 |
| RX 目标反汇编 | GCC 与 ARMClang Cortex-M4 严格 C99 实测；前后四函数10/100/102/10 B，RO32B、RW/ZI0；DMB 与位置同步方向存在，未引入 libatomic/__atomic/__sync 外部调用或IRQ锁 | 同上；静态结果非WCET |
| R1 产品失败重试 | 旧坏绑定：挂回调后bind=1且收到4、丢2；新：安装0、bind0、callback0，无入队，修复配置后正常；正常/IRQ安装失败重试通过 | 3/3，normal、bad-config、irq-failure |
| 正式 TurnLamp Keil | 通过生成入口刷新工程后正式源清单新增2项，config不变；81/81，Keil 0/0；本项阶段结果 | 原生工程实际Rebuild 81/81，0/0；刷新与原工程HEX逐字一致 |
| 全量 Host/DBC 与双目标 | 候选2前轮Host40/40；DBC33/34既有用户注释严格字节不一致，非功能回归；本轮不放宽 | Host 41/41（含 Driver/Shell 与 BusOff 的两个 unittest、R1）；独立产品2/2（test_button、test_bus）；DBC 35/36，唯一严格文字旧差异保留 |

注：表中历史/组合/独审复跑是各自证据，不能相加作为新增测试数，也不能借软件/历史证据宣称当前普通产品全部功能已板验（本版普通TurnLamp仅周期TX窄项）。组合报告 SHA-256 `c2154e2fec120255048669881bdfe2ffb5430a36dd6f137cd12cb0ac88eddcde`，86/86清单验证。DBC 唯一失败是 TurnLamp 生成文本严格字节检查；重新生成16项，13/16逐字一致、16/16除注释空白外词法一致，用户三项注释不覆盖，不放宽断言。首次并行另出现 WinError32 清理冲突，串行不复现；三个未执行非法映射负例独立通过。

| 目标 | 编译/错误/警告（Keil） | Code/RO/RW/ZI，B | 普通 HEX SHA-256 |
|---|---|---|---|
| EVB | 118/118；0/0 | 224780/13444/2624/23116 | `7f090d23843d9e375d004402745b4ec6953905d7b1ef8cdbb5456f27bc988dea` |
| 原生 TurnLamp | 81/81；0/0 | 89488/2524/480/9548 | `598e38fe9ce7059d5722e10e0cf6219cb9f98c7dcd446baf6af565899a6c6379` |

相对上一链路冻结版 EVB +536/-44/0/0 B、TurnLamp +160/0/0/0 B；ARMClang V6.24，隔离真实配置/工程生成及原生编译，不以构建结果证明物理时延，0/0仅 Keil。

## 4. 真实原厂风险：高 DLC 与硬件在途

高 DLC 分层：CVM0146 Classic RX 数据邮箱配置8字节，UFM在 SDK GetRxMsg 返回后才限制交付DLC=8。原厂内部解码 DLC 9～15 对应 CAN FD 数据长度，若硅片将这些编码原样交给经典邮箱，则读长度可能超过该邮箱的数据区。独立 Host 使用未改原厂 flexcan_drv.c 和 reg 头，raw DLC8…15 实际长度 8/12/16/20/24/32/48/64 B；DLC9 返回末四字节18191A1B，即邻 MB C/S 哨兵 0x18191A1B；DLC15 读取后续56 B邻 MB哨兵、末字节4F。SDK的64B目标data前后 canary AABBCCDD/DEADBEEF 保持。**这是函数真实跨邮箱读取行为，不是C对象越界证明，也不代表经典硅片在实际线上一定保留这些DLC。** 原始归档与可复跑日志在本地受控的高 DLC 独立复跑归档，包含 `probe.c`、`replay.py`、`README.md` 和 `dlc-20261224T055131069667Z.json`。日志独立复跑8/8，日志 SHA-256 `70cf36ea1fec18fc8fb0032f3079e5a3e0fcb79bd5cc1735f95a91497e458e38`，原厂flexcan_drv.c SHA-256 `a71f7bd2669d319305afc71fc36d245ae6796ac53246d3230dbf2e731b187b3f`。目前保留原厂，异常DLC物理前提及影响待独立审批、可观测的硬件试验，不把常规8字节Host或台架通信用例当作已验证DLC9～15。

[既有 CB3/4 实板专项](CB-3-CB-4-收发缓冲拆分记录.md) §8 H0 同槽真实OFF前后仍在硬件并恢复发送，正式采集 INDETERMINATE；§10 单次 CAN0 短断链探针 PASS，S在观察到故障后软件清理，H线上出现但不独证同槽跨 OFF 驻留。SDK 自动恢复和合法等待不改；不主动改BOFFREC、不用Abort/重配置宣称安全撤回已提交帧。无界 Configure/Abort 仍存在，既有Shell regs会消耗部分错误细节。批前快照与提交之间存在竞态，代际只计观察批次、不能当物理故障次数。

## 5. 本轮普通产品实板及安全门禁



普通 EVB 配置 FLASH_NVM=1，启动 cvm_nvm_init 调用 Fee/Nvm 配置及 Nvm_ReadAll，运行主函数推进真实 DFlash probe/program/read/erase，因此不能依靠“不执行Shell命令”消除访问，未批准存储操作时不得直接烧入普通 EVB。若后续使用隔离 NVM-off EVB 而非普通产品，必须独立确认链接路径及明确版本。

普通 TurnLamp 仅 CAN0，组合实际 MAP 已确认：链接 Mcu_Init→FlashDrv_Init→FlashDrv_GetEeeEn 只读 EEEVLD 并初始化 RAM 描述符，不存在 NVM/FEE 或 DFlash/EEE内容读写命令入口。不是完全不读Flash控制寄存器。普通原生HEX连续92092 B，范围 [0x0,0x167BC)，覆盖PFlash扇区0～44、2048B/扇区，末尾68B不在HEX数据内，按原片保存。安全原镜像整片PFlash双备份、批准范围按扇区写并保尾、全量读回、恢复原镜像后整片逐字验证；禁止mass erase、DFlash读写及EEE/EEPROM操作。普通产品实际观测见下节；未执行的输入与LED验证不列作通过。

### 5.1 真实普通 TurnLamp 周期通信与恢复（双独审窄项通过）

组合原生 HEX 与构建清单对应，MAP SHA-256 `d436e637cf2e65113cf290fa49dda01159405e342b46c9e0799f729f705a04ab`。本次没有派生测试图像或主动应用测试帧；仅观察独立 EVB 上普通产品开机后的 CAN0 周期发送，CAN1 同时监听。台架批准临时烧录后恢复；整片 PFlash 1 MiB 双独立备份一致，临时与恢复均仅改 Bank0 的 45 个扇区（0x0..0x167FF），保存 HEX 之外末 68 B（含实际非FF内容），临时读回完整投影匹配，恢复全片 SHA256及逐字节相等。未读写 DFlash/EEE 内容，不作其内容验证，不执行 mass erase。十次VTref离散样本4.851–4.872 V，四组三点4.871–4.908 V；不是全程供电裕量或波形测量。

| 严格窗口 | CAN0 raw帧 | 0x182 数量/间隔中位数 | 0x183 数量/间隔中位数 |
|---|---:|---:|---:|
| 原镜像 2998.98 ms | 90 | 30 / 100.10ms | 60 / 50.28ms |
| 普通组合镜像 5484.85 ms | 165 | 55 / 100.10ms | 110 / 49.82ms |
| 原镜像恢复 3001.75 ms | 90 | 30 / 100.10ms | 60 / 50.27ms |

中间严格窗口的Kvaser时钟范围 t0→t1 为1982513→2530998（10µs，后续采集end=2531215），PC独立5484.6808 ms；0x182间隔 min/median/max 100.09/100.10/100.15ms，0x183 49.71/49.82/50.38ms。三窗全部标准数据DLC8、flags2，0x182八字节全0，0x183为0000871300000000；147个严格t0以前历史帧（含2个历史不稳定负载）不计入新窗口。CAN1本轮无业务，两路各窗错误帧及overrun均0。冻结126/126项证据核验，SHA清单 `e4e4a25691f53b26ce434421ec34bf99ca53ff408be1e44a8512081195a62db5`。

**范围判断：** 此普通镜像周期TX线上观测与全片恢复通过窄项双独审；未主动发送测试请求，不证明RX功能、短Bus-Off新专项、所有四口物理通信、TJA1043、STB/TXD波形、硬件邮箱撤回、新版最坏ISR/前台耗时或栈水位。历史 H0 与短断链探针结果按原归档边界保留。普通EVB仍未上板（存储风险），DFlash未测试。

## 6. ISO-TP / UDS 准入与剩余风险

| 剩余项 | 现有边界及进入C3前需建立合同 |
|---|---|
| 驱动合法握手与高DLC | SDK无界Configure/Abort仍保留；避免诊断路径依赖有界撤回。异常DLC与硬件真实触发条件另证 |
| Bus-Off 与帧龄 | 清软件队列且已观察的代际不相等；快照后竞态与硬件在途不保证。周期值恢复取当前值；不可盲目重放主动响应或命令 |
| 诊断事务 | 请求与响应ID不是会话身份。ISO-TP/UDS须验证旧响应、晚完成/失败回调、终结后新请求及RX时戳，先明确事务取消/代际与接收侧有效期，再决定是否新增专属接口；不为每条普通DBC帧扩字段 |
| 产品停产/授权 | TX停产与撤销已入软队列区分；离线后的旧RX、RTE授权条件为产品合同。接收侧需考虑有效期、新会话、幂等令牌，而非单靠滚动序号 |
| 物理覆盖 | CAN2/3线路未连、TJA1043未板载；TJA1042 STB/TXD实际时序需外部探点；本轮未证明最坏ISR/前台耗时与栈水位 |
| 生成策略 | 当前手写路由精确诊断在DBC通配之前，新配置演进需要工具侧诊断优先及独立fence反例；不增加运行时路由管理器 |

用户已批准先C3.1/C3.2证据验证，按[诊断演进路线](../../06-开发与交付/诊断通信/ISO-TP与UDS演进路线.md)进行；具体实现方案待真实确认条件结果评审。当前窄项通过不表示所有CAN硬件和故障策略已闭环。

## 附录：受控证据类别（不随公开文档发布）

- 四口 Driver 与 Shell 所有权专项：function/style/polish、test源清单、red/green、polish-host。
- 公共合同注释专项：8份纯注释清单及前后原件。
- CanBuf RX 标准原子专项：报告、candidate、测试结果、反汇编、guard诊断、目标结果。
- TurnLamp 初始化及原生工程专项：R1/Keil冻结、红绿日志、最终R1回归、正式项目生成/编译及HEX/MAP/AXF。
- 本轮组合软件验收：本轮组合输入冻结、分组、REPORT.zh-CN.md 最终软件证据及原生目标文件。
- 本轮普通 TurnLamp 实板窄项：脱敏结论的本地追溯入口，原始板测及设备信息不随公开文档提交。
