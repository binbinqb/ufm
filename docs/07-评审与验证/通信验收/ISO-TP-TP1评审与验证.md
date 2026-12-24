# ISO-TP TP1 评审与验证：旧版缺陷基线与软件验收

> 2026-12-24。§1–4保留**整改前基线**与已批准 TP1 方案的检验约束；§5记录最终候选2实际软件验收通过及未验边界。保留旧红例/对照且不把不可见原归档误称为本轮复跑。TP2 依赖 C3.2 完成语义，TP3 只计划 Host/模拟产品验证；本阶段不宣称实物产品验证。

## 1. 冻结与复现范围

[ISO-TP 增量整改设计](../../03-框架设计/通信层/ISO-TP设计.md) 经双独审，用户已批准 TP1。整改前 [CAN isotp.c](../../../src/mid/isotp/isotp.c) SHA-256 `03d9111c4227044bc9a00e6c3a68fdd6c3a08fc75b5941976c0d885e14af8112`、[isotp.h](../../../src/mid/isotp/isotp.h) `c45fcaf598600b182e54c99752824e222b62ce5a48c8503bb00ba8a2a4c85313`，产品真实 [comm.c](../../../src/tasks/cvm0146_evb/comm.c) `e781162c243960f607ad0126c0abd50e1197e0a2fde1ec90f9e3a2bfeb068ef2` 与 [canif_cfg.c](../../../src/tasks/cvm0146_evb/canif_cfg.c) `a8d7060bc5a9fab98908b058094ef58fb5578ca6ad616962ed590d17ea4b09b0`。GCC 16.2.0，C99 -Wall -Wextra -Werror -O0 -g；核心真实 isotp.c，替换发送与时钟；产品编译真实EVB comm/CanIf/CanBuf/ISO-TP/UDS 10/22/3E、DBC和生成绑定，使用控制器及时钟替身。均未改生产源码，也未连接设备。

| 复现类别 | 原结果 | 冻结证据 |
|---|---:|---|
| 核心 40 独立进程 | 28 RED，12 PASS 对照 | review.c `e55e2646321c830c6a9eb13ab5d3a0db5396482c84ab684bdb05b35190c0e87a`；result.json `54943e09f6e19db60f9c2c6f6c3eb24eb3788a5b3e897081b2d47bf889fcc2eb` |
| 模拟真实产品 10 独立进程 | 5 RED，5 PASS 对照 | review.c `d15d0f6312da98bd5179f18d2f2171fda2798aaba9eed4b8bd2d6ad0ce84b193`；result.json `244192b9ae16429943156efbf52eaa148bbef6050cef8afadf9eb80f5d8cebb9` |

50进程合计33红17对照，不是50项相互独立缺陷；RED进程退出10为合同断言触发，空参3例退出3221225477（0xC0000005，访问异常）。原日志与脚本当时受控归档，当前原目录不可见；以下为当时实际观测的已记录摘要，不随公开文档发布原始日志。

## 2. 核心原28红及下一步

| 原用例 | 原始观测 | TP1验收归属 |
|---|---|---|
| sf_cap | cap不足仍改哨兵rx[1]=85，size=2 | A：拒绝容量不足，原槽不改 |
| tx_zero | rc=0 sent=1 PCI=00 | A：长度0非法，不发 |
| tx_null / obj_null / rx_null | 三个独立进程访问异常 | A：安全返回/忽略，无回调/越界 |
| tx_4096 | rc=0 sent=1 FF PCI=10 00 | A：拒绝4096 |
| with_id | 请求0x701实际发7e8 | A：非配置ID明确拒绝 |
| wrong_sf_id | take=OK n=2 | B：拒非配置ID |
| wrong_ff_id / functional_ff | 各FC=1、RX状态1 | B：未授权请求不发FC |
| full_sf_overwrite | 原22 SDU被16替换，功能标记改变 | B：保FULL |
| full_ff_overwrite / full_overflow | 原22 SDU丢失，take=-5 | B：保FULL |
| fc_initial_fail / fc_block_fail | FC失败仍交付8B/15B | B：终止部分RX，无完整SDU |
| wrong_fc_id / functional_fc | 各sent=2 TX结束 | B：不授权CF |
| midblock_wait | sent=3，remain=1 | 原断言替代：忽略非等待FC，无WFT/BS/STmin/deadline变化；已有CF资格仍可发送 |
| midblock_cts | remain=65535、st=0 | C：非等待CTS不改变参数 |
| invalid_fs_refresh | deadline=190、status1、result0 | C：明确错误且不续期 |
| reserved_stmin_zero | sent=3，st=0 | C：127ms保守政策，不受无关BS计时误杀 |
| late_fc | sent=2 | C：已超期WAIT_FC不授权 |
| late_cf | take=0 n=8 | C：处理时间已经超界不交SDU |
| late_poll_cf | sent=2、deadline=201 | 原断言替代：已CTS的正常等待不受旧BS限制；WAIT_FC超期不得发额外CF |
| truncated_receive | take=0 n=1，原2B被消费 | B：短目标返回overflow，保原FULL、输出不改 |
| abort_full | Abort后take=0 n=2 | B：未取FULL明确失效 |
| tx_false_done | sent=2 status0 offset8，无完成事件 | 保留原红，TP2依赖真实确认；TP1不伪造完成 |
| cf_send_error_status | status2、protocol0 | C：明确失败结果 |

合计25个独立核心旧红待转绿，2个按正确合同重断言（不是原红自动通过），1个保留待TP2。错误空参、不同地址与FULL重试边界必须实际复测，不因EVB上层路由拦截而省掉核心。

12个核心原对照全部需保留：`control_sf`（功能SF及只消费一次）；`control_rx`（15B物理多帧重组）；`control_wrong_sn`（错误SN不交付）；`control_wrong_cf_id`（错误CF不破坏原事务、正确CF继续）；`control_short_cf`（短CF拒绝但后续正确帧完成）；`control_tx_bs`；`control_wait_limit`；`control_overflow`；`control_cr_timeout`；`control_bs_timeout`；`control_sn_roll`；`control_max_4095`。12个原进程全部退出0。

## 3. 模拟产品10个原场景

| 原用例 | 原结果 | TP1/后置 |
|---|---|---|
| epoch_old_rx | generation+1后旧SF仍导致模拟控制器响应提交1次 | TP3后置 |
| epoch_rx_resume | 旧FF跨代际后CF仍导致模拟长响应FF提交1次 | TP3后置 |
| epoch_tx_resume | 旧TX FF跨代际后FC仍导致模拟控制器CF提交1次 | TP3后置 |
| fc_queue_full | 模拟控制器FC提交0，旧RX长响应FF提交1、drop=1（非物理线观测） | TP1-B应绿；TP3继续回归 |
| fresh_capture_late_dispatch | 模拟CF捕获99、分发101，及时帧被丢，模拟响应FF提交0 | TP3后置原始ISR时间及顺序 |
| control_func_ff / control_func_fc | 两进程PASS | 保持功能寻址仅SF |
| control_route | PASS | 保持合法路由 |
| control_observed_offline | PASS | 已观察离线中止行为保留 |
| control_peer_queue | PASS（CAN0代际变化，a=0 b=1） | 独立端口隔离保留 |

产品真实测试替身与核心测试不能相加声称同一缺陷独立两个实板结果。四个代际/及时捕获后置红例保留；TP1解决FC提交明确拒绝。无真实产品，不以EVB或Host结果替代量产实物。

## 4. TP1候选预定验收门

| 原基线类别 | 数量与判据 |
|---|---|
| 应绿 | 26（25核心+FC队满实际产品） |
| 保留原正例 | 17（12核心+5产品） |
| 仅替代错误断言合同 | 2（midblock_wait、late_poll_cf）；原版记录不可覆盖 |
| 保留后置红 | 5（tx_false_done、三代际、及时捕获晚分发） |

新测试逐小组：所有入口初始化失败/合法重试/NULL inactive守卫及调用链失败发生于CanIf挂回调前；TX/RX小容量、1B/7B/8B/4095B、4096拒绝、短目标保FULL且足量重取；同物理合法新SF/FF可替换未完成RX、非法/功能不抢占，FULL不覆盖；实际处理时严格deadline 100仍合法101过期，合法FC/WAIT/非法FS、仅WAIT_FC的N_Bs超时、127ms保守STmin及0/1/126/127/128ms提交边界、下一BS重授参数。TP1没有硬件完成确认也没有真实ISR capture，不能把这些提交时间用例当线级时序。

每个候选同时冻结实际生产源/测试清单、GCC红绿、正常回归、双目标实际构建与静态资源、独立功能及规范(Doxygen)签收。用户已有注释与SDK/reg保持不动。与[现行CAN验证](CAN链路收口验收.md)、[C3.1发送完成语义](C3-1-发送完成语义验证.md)、[诊断演进路线](../../06-开发与交付/诊断通信/ISO-TP与UDS演进路线.md)分别取证，避免借台架旧镜像判定新版本。

候选实际结果见§5；上述原测试和预定验收门保留作对照。

## 5. TP1 候选2封版软件验收（2026-12-24）

**判定：TP1 软件验收通过，未上板、未Git提交本轮。** 两位独立功能/规范审查签收，真实Git导出快照完整Host/DBC及双原生目标构建通过。TP2/TP3真实完成、代际及接收时标仍开放；TP3计划仅Host/模拟产品，不声明实物产品资格。

### 5.1 冻结与修改文件

候选2 `final2.json` SHA-256 `f2c2fa3c4c18b03babb0274ad8fb5ad5eb9238c9f33551688dfddb1d318cbb5c`，43/43冻结清单 SHA `ccf7d4d26fe072d2e0f427d835cad0df6b264c77c0f0bb7c0f6ebf3aa997a3ad`。候选2 [isotp.c](../../../src/mid/isotp/isotp.c) SHA `c2ba1b5fca006c630ee3b89ed0c0fc5add6f8153547c1c9994a8bc35fe0a64b7`、[isotp.h](../../../src/mid/isotp/isotp.h) `264c904f5dbb3d425627995ed7098f3d7a5d564eeecbf33448db750d0efea278`。相对整改前共11路径（生产7、测试4）；相对候选1仅 isotp.c 与 isotp_tp1.c 两路径变化。

| 类别/文件 | 实际修改 |
|---|---|
| src/mid/isotp/isotp.c / isotp.h | 入口资格、STD11固定ID/长度/容量、RX寿命、FC错误、WAIT_FC与提交计时；Init返回状态 |
| src/mid/uds/stack/uds.c / uds.h | 初始化返回、active及NULL守卫，未激活不推进 |
| src/mid/uds/user/uds_user.c / uds_elapsed.h | 潜伏用户入口失败停止；elapsed前台资格守卫 |
| src/tasks/cvm0146_evb/comm.c | 诊断初始化失败在CanIf发布RX回调前退出 |
| tests：tools/can_dbc_tools/tests/uds_elapsed.c | 正常活动资格及时间对照 |
| tests：scripts/tests/isotp_tp1.c / isotp_tp1_product.c / test_isotp_tp1.py | 永久核心、真实EVB初始化失败/重试及正式测试入口 |

保留7个ISO-TP公开符号及现有RET数值；最小ready字段和Init返回声明发生变化，全量重编，不承诺ABI兼容。不改厂商SDK/reg、LIN同名栈、CAN Driver、CanIf、DBC/RTE生成件及其他UDS服务。

### 5.2 审查中发现的新缺陷复现—最小修复

候选1在旧物理FF已获CTS、RX cap8且仍欠CF时收到同物理申报长度9的FF，会清掉旧RX并额外发送overflow FC（未满足完整校验才能替换旧事务的设计）。永久fixture同一源码SHA `03666f9b0596114576b0ded95451b719625b64731d28482cd7acbbfe013e9eaf`：旧候选1 rc3221226505，314行断言 sent==1U 且 receiveStatus 原样保持失败；候选2直接运行rc0。最小修复仅当RX IDLE才发overflow FC并记错误，RX INPROGRESS拒绝超容量新FF，不改原接收数据、长度、offset、SN、BS、协议结果及CR期限；下一正确CF重组原8B完整SDU（0..7）。空闲超限、FULL及同物理合法替换的既有边界继续回归。功能、规范双独审均签收最终候选。

### 5.3 主机与历史证据（不可混算）

| 入口 | 结果及边界 |
|---|---|
| 原40核心+10模拟产品进程 | 当时实际观察：基线33红17对照，候选1复跑37/40+6/10退出0；26应修红转绿+17旧对照，2合同替代原断言仍红、5后置仍红。原日志目录现不可见；历史记录SHA `f516e6ef6b8c199cffa63f3d20ddd9a463028c560e253c3f13e6339aeb415f46`。不称此次候选2重新执行了原50个进程。 |
| 候选2新永久核心、实际EVB绑定 | 正式2/2，通过7组核心、256个STmin编码、最大4095B完整586帧、SN回卷、canary、超容量替换防线，以及EVB配置错误时0 RX callbacks、0 bound、合法重试成功。正式日志 `15c012c2beddc5495753e4288a2f4d5b4b7f214e45dbddc2651ea577e650becc`。 |
| 独立elapsed | 1/1，正常活动资格及时间推进；日志 `87eaf2dfa2d738fff29aa984737390248b07455de17d9a685e89b3f2394dd4fd`。 |
| 完整Host | 43/43，真实Git导出候选输入；日志 `10043776c57ae7186a7473bd04db94bf3d845150feebfa590dc78df8e36504a1`。新TP1入口已包含在此计数，不重复叠加。 |
| 完整DBC工具 | 36/36，严格生成门禁照常执行；日志 `5282899a167e755e65e74aecf0b6b488cf78f41b94023094d521ce8996a68325`。本次输入为Git导出及仅11路径覆盖，不以其结果声称历史本地用户注释差已消失。 |

本轮历史保留五红：tx_false_done（TP2）；epoch_old_rx、epoch_rx_resume、epoch_tx_resume、fresh_capture_late_dispatch（TP3）。两个替代断言意义：非WAIT_FC的midblock WAIT必须忽略且不更改计时/授权，已有CF资格仍能推进；late_poll_cf不把旧100ms BS当通用后续发送期限，已CTS不受旧BS误限。上述合同已由候选2新永久套件针对性覆盖，不能抹去旧日志。

### 5.4 实际组合目标、资源和保护边界

独立组合结构化结果 SHA `a784c3f34a01c1e0315a300f8b61e6788348bd9657475992ee411f8c12eb2bd6`，REPORT.zh-CN.md SHA `087fe09e11db12f9cdb844199567d29b7a9821b337772711a6850d62d8bd8d0d`，86/86证据清单 SHA `f2da517702a04ed1142e8ed19c63e9c890bf1188aa5b65ac9908ca22e591cb27`。以真实Git e849639 导出基线6180路径、候选6183路径，唯一差异11路径，候选输入清单SHA `389c44c6e7726b890d5db7af4f5e90814efd9a396438f04dc8dff48e5be79e36`。EVB基线/候选使用相同固定新version，按实际cfg/cfgc、make prj与Keil ARMClang构建；两EVB的118个编译单元清单完全一致，实际发生C源码变化的编译单元为 isotp.c/uds.c/comm.c，潜伏uds_user.c不纳入原EVB源清单。TurnLamp按原生工程直接重编。0/0仅指相应Keil编译错误/警告，不代替运行时证明。

| 产品/版本 | 编译单元、错误/警告 | Code / RO / RW / ZI（B） | HEX SHA-256 |
|---|---|---|---|
| EVB 基线 | 118/118；0/0 | 224780 / 13444 / 2624 / 23116 | `7397ece9368f41d30626d15d694d244c012bcfff933e174896f7884e06acda31` |
| EVB TP1 | 118/118；0/0 | 225668 / 13484 / 2624 / 23116 | `ac722133949cc3d360b37b39b9be968ee714da80308a0e768592bead52b08a62` |
| TurnLamp 原生TP1 | 81/81；0/0 | 89488 / 2524 / 480 / 9548 | `598e38fe9ce7059d5722e10e0cf6219cb9f98c7dcd446baf6af565899a6c6379` |

EVB ROM（Code+RO）+928 B、静态RAM（RW+ZI）不变。目标 ARMClang sizeof(IsoTpType)=96 B、sizeof(UdsType)=4280 B，基线及候选相同；MAP中静态uds 4280 B且地址同为0x20002d80。Host布局128/4328 B亦保持，不能外推不同ABI或最坏运行栈。TurnLamp HEX与之前CAN链路提交的普通镜像逐字相同，未因为TP1增加ROM/RAM；不等于再上板。潜伏未编入EVB的uds_user.c另作实际原/新ARMClang单元编译均0/0，不证明已启用相关服务。独立脚本首次误将潜伏文件要求纳入EVB编译清单而预检退出，修正预检后完成真实构建；不是产品编译失败。

SDK/reg142及原build40均逐字不变、基线/候选完整性成立、HEAD/index及实际live输入未改变。未执行真实TP1实板、新版线级时限/栈水位，未覆盖其他产品配置或诊断/Shell开关组合，不能据此声明量产产品或全功能验证。

**后续门槛：** C3.2真实完成合同仍是TP2前置（不以当前提交成功判断控制器完成）；TP3需模拟产品的代际/接收时标、单前台顺序与旧帧边界。TP1验收只覆盖本轮获批软件范围，不自动授权C3.2、实板或其他UDS服务。
