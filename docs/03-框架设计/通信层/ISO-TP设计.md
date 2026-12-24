# UFM ISO-TP 增量整改设计（TP1已实现，软件验收通过）

> 2026-12-24。用户已批准先实施 TP1，TP2须等待C3.2完成后再审真实确认与时序；TP3没有实际产品，仅Host/模拟产品验证。本设计及TP1最终候选已通过独立功能/规范审查和完整软件回归；无新TP1板验、未Git提交本轮。本篇说明已复现缺陷、最小改法、现有功能保留与验收；C3.1-A 真实正常ACK的窄阳性独立留证，联合试验原判 INDETERMINATE，C3.1-B/C及C3.2完成合同仍未闭环。TP1可独立设计和测试；TP2依赖可靠完成与事务身份；TP3处理产品代际/时间和真实总线。本篇记录TP1已实现合同与后续演进设计，源证及范围见[TP1评审与验证](../../07-评审与验证/通信验收/ISO-TP-TP1评审与验证.md) §5；原厂SDK/reg、LIN栈、Driver/CanIf未改。

## 1. 位置、职责及保留的设计

```text
CAN Driver ISR -> CanIf RX 整帧、原始时标、路由（精确诊断先匹配）
          -> EVB comm_diag_receive -> IsoTp_HandleIncomingCanMsg
              RX SF/FF/CF -> 完整SDU槽(FULL) -> IsoTp_Receive -> Uds_Run分发
              TX流控 FC -> IsoTp TX 状态

UDS响应 -> IsoTp_Send -> 静态TX buffer -> SF/FF/CF组帧 -> diag_send
                                                   -> CanIf -> Driver/MB
                           当前返回OK只表示入软件队，非控制器完成
                           TP2候选：同一token完成观察后才推进分段
前台 poll/run -> 状态/确认/有效RX/超时与后续发送，唯一协议状态所有者
```

ISO-TP只做协议帧、寻址检查、分段重组、流控、缓冲寿命与传输错误；不决定UDS SID/NRC/会话，不管理DBC/RTE，不操作GPIO、SDK或MB。保留两个静态caller buffer（由调用方提供、有效期贯穿link，TX/RX不重叠；作为前置合同，不新增通用地址区间比较）、一个 `IsoTpType` 对象和 `IsoTp_Params` 参数、现有前台轮询、现有发送/接收适配回调、BS/SN及既有物理/功能路由。旧 `src/mid/isotp_lin/` 同名独立模块不改，不引入PduR、任务、通用传输管理器、heap或移植整个第三方栈。

范围：Classic CAN、标准11bit normal addressing、EVB CAN0功能/物理请求0x7DF/0x7E0→响应0x7E8，功能只允许SF。TP SDU有效长度1..4095，SF载荷1..7，FF 12bit总长度8..4095且首帧DLC8；不支持扩展长度FF、CAN FD及扩展/混合寻址。旧API使用uint32_t且未限制11位，不能据此说旧代码从未接收29位数值；当前唯一已启用CAN产品profile为STD11，本轮有意收敛支持合同。API无IDE，不能可靠区分数值较小的扩展帧与标准帧，产品精确路由仍需校验IDE；未来扩展需显式IDE及端点标识另案，不混入TP1。真实上层容量可小于4095，由配置约束。1 byte合法TP SDU必须完整交还UDS；UDS判断SID/minLen/NRC，并非在TP层武断拒绝。异常TP输入不得伪造UDS请求或NRC。

## 2. 整改前已复现的问题与整改分组

整改前基线 `src/mid/isotp/isotp.c` SHA-256 `03d9111c4227044bc9a00e6c3a68fdd6c3a08fc75b5941976c0d885e14af8112`、头 `c45fcaf598600b182e54c99752824e222b62ce5a48c8503bb00ba8a2a4c85313`。以真实实现 GCC C99 -Wall -Wextra -Werror 编译，核心40个独立进程，28红12对照；产品实际 comm/CanIf/CanBuf/UDS/DBC 及生成绑定10个进程，5红5对照。合计50进程33红17对照，**不是50个独立缺陷，也不是修复后绿测**。参考库比较不是UFM缺陷的唯一依据。

| 结构位置、现象 | 具体不正确行为（原红证据） | 分组 |
|---|---|---|
| isotp.c:330–351 SF复制 | recv capacity=1时收到2B改写哨兵；实际 rx[1]=85 | TP1-A |
| :462–504 Send/WithId | 零长仍发PCI00；payload NULL/obj NULL崩溃；4096产生FF 10 00；请求WithId=0x701却实际发7e8 | TP1-A |
| :532–616 SF/FF路径；:671–680 FC | 非法ID SF/FF/FC被接收；功能FF/FC被处理，发送FC及CF；核心必须独立检查，EVB wrapper现已拦功能非SF及其他路由ID | TP1-B |
| :554–616 FULL与失败 | FULL后新SF覆盖原请求；新FF或超容量FF使原FULL消失；初始/块末FC提交失败仍继续重组并交付8/15B | TP1-B |
| :634–719 FC状态、STmin | 非WAIT_FC中收到WAIT/CTS可修改状态参数、WFT或BS，原传输继续推进；非法FS刷新期限；保留STmin被解成0。是否对意外FC忽略或中止由明确合同决定，核心问题是意外帧不应改变授权和计时 | TP1-C（状态门控）、TP2（确认后等待） |
| :671–685、634–648、815–845 | late FC/CF仍被接受；Poll在到期检查前可先发CF并刷新deadline | TP1-C（核心先检查），TP3（使用ISR时标） |
| :730–771 | 目标区小，复制1B返回成功且消费2B原消息；Abort不清FULL | TP1-B |
| :318–324、815–845 | 只有入队就推进offset/SN/BS并提早结束；发送CF错误未同步失败协议结果 | TP1-C（明确错误），TP2（确认推进） |
| EVB comm.c:70–95,117–131,198–212 | 观察到新代际+1但旧SF响应；旧FF后新代际+1再CF仍出长响应；旧TX FF跨代际后FC仍提交旧CF；FC队满失败仍交付长请求；CF在tick99进入、101分发却先timeout丢掉合法帧 | TP3（绑定及顺序），FC失败防线TP1-B |

保留的正常对照（不能以新状态机回归为代价）：核心功能SF单次消费、物理多帧、错误SN中止、错误CF地址不覆盖、短CF不刷新/后续合法CF仍能收齐、TX按BS推进、有限WAIT、overflow拒绝、CR/BS超时、SN 15→0、4095最大长度；产品正常物理/功能路由、真实诊断FC、已观测离线中止、其他port隔离等5个对照。12+5项继续使用原真实测试入口。

## 3. TP1：已修复无须硬件确认的结构性缺陷

### TP1-A 参数资格、长度和输出边界

入口先检查对象、初始化资格、指针、配置与长度，再读/写，保证普通错误请求不污染当前有效事务。保留现有7个公开符号（完整拼写下表）。TP1-A 已选方案：`IsoTp_Init` 从 void 改为 `int8_t` 返回现有RET；采用最小可见ready字段，合法配置才最后发布ready，配置失败时静态/零初始化对象保持未就绪、不能调用任何未初始化回调；合法重新初始化恢复资格。失败直接返回调用方比仅在实例内部记录ready更容易发现初始化链路错误，避免下游CanIf已经挂回调却未初始化成功。NULL obj不能访问对象。合法配置允许小容量，真正请求仍受容量与线长双重约束；收发ID为标准11位，物理、功能请求和响应三ID互不相同（当前固定STD11产品选择，防自回送；不冒称普适ISO规则）。初始化对象不是任意未初始化内存，也不宣称重新初始化可撤销硬件旧帧。

| 函数（现有返回） | 增量合同 |
|---|---|
| int8_t IsoTp_Init（已选修改返回类型） | 校验obj/params、收发非NULL静态区、非零容量、标准11位合法端点ID（三个ID互不相同）及必需回调；返回已有RET，ready最后发布；失败对象未就绪，合法静止重初始化恢复，不能凭init宣称硬件旧帧撤销 |
| int8_t IsoTp_Send | obj/payload/资格检查先行；1..min(send cap,4095)，错误不复制/发帧；active不覆盖 |
| int8_t IsoTp_SendWithId | 保留符号，固定sendId不匹配明确拒绝，不 silently忽略参数；全仓当前仅Send内部调用其自身版本。不新增多目标寻址 |
| void IsoTp_HandleIncomingCanMsg | obj/data/资格及DLC 2..8，合法ID/PCI/状态后才读；帧检查失败不改变非所属事务 |
| int8_t IsoTp_Receive | obj/输出指针合法，FULL才可消费；payload_size不足返回现有OVERFLOW，输出保持不变，不消费原FULL；完整复制才返回OK |
| void IsoTp_Abort | 安全空参；活动TX置ERROR令资格失效但不清sendSize/offset；未完成/已FULL未取RX清size/offset并置IDLE，无整块清零；不承诺撤销硬件或取消已执行UDS动作 |
| void IsoTp_Poll | 非法/未就绪不运行，检查到期和当前状态后有限推进，不构造无限忙等 |

保留现有 RET=0/-1…-7 的数值，错误码按现有命名复用，不引入假成功；若TP2有明确新状态需要新增具名值再独立评审。本次Init返回声明及最小必要结构字段改变，不承诺ABI兼容，声明/所有调用与测试同步且全量重编；LIN同名栈不碰。关键调用关系、参数及返回值简洁Doxygen，内部注释集中在PCI字段、时序及状态守卫。

分配buf容量不等于允许发送4096，现有EVB 4096 RX可用最大4095；SF必须同时满足声明值≤实际剩余字节且≤receiveBufferSize。FF已有正确8B、长度8..4095及容量门槛，保留；CF保持每段 `min(remaining,7)` 与错误序号处理，通过FF/CF状态与剩余量不变量保证offset≤size，再检查被期待段长度后复制，不另加独立offset guard。填充依既有0填充策略，不顺便引入其他标准未确认功能。红测和原最大4095正例在同一组。

初始化传播链（只改现有调用，不增服务）：`IsoTp_Init` 返回RET → `Uds_Init` 同步改为返回初始化状态 → EVB `diag_init` 返回并由 `comm_init` 检查失败，必须在 `canif_init` 发布RX回调之前停止，无假成功或半装回调。现有但未编入的 `src/mid/uds/user/uds_user.c::Uds_UserInit` 保持void，调用失败即return且 `UdsType.active=false`；NULL或inactive `Uds_Run`、`Uds_Tick`、`uds_advance_ms` 不推进计时、不回调。`src/mid/uds/user/uds_elapsed.h`加必要guard，`tools/can_dbc_tools/tests/uds_elapsed.c`同步检查初始化并为正常时间对照显式置active=true，不能让不运行的对象假通过。实际声明与所有调用同批修改，成功、非法参数、失败重试及未就绪回调拒绝均须有正负例。

### TP1-B 寻址、RX所有权及FC提交错误

```text
收到数据帧
  ├─ 非配置ID/非法DLC/PCI -> 忽略（不改变已拥有事务）
  ├─ 功能ID -> 仅 SF，任何 FF/CF/FC 不允许进入传输状态
  └─ 物理ID
        RX IDLE + SF合法 -> FULL（完整SDU占有）
        RX IDLE + FF合法 -> FC提交 -> WAIT_CF（TP1仍是旧提交边界）
              FC明确拒绝 -> RX IDLE/ERROR（取消部分组帧）
        RX WAIT_CF + 同一物理地址的合法新SF/FF -> 全部校验后替换未完成RX
                     + 不同地址/非法新SF/FF -> 保留原RX
                     + 合法所属CF -> 积累 → FULL / 到BS边界再FC
              错SN -> 结束本RX；短CF按保留策略拒绝且不刷新，允许合法后续
              FC再次拒绝 -> 结束本RX，不能接着交UDS
        RX FULL -> 不覆盖、不更新长度、不消费、不发与新请求有关的FC
              仅完整Receive/显式Abort -> IDLE
```

同一对象只有一个RX完成槽；FULL保旧是UFM产品API合同，不虚称每一条标准原文。接收未完成时保留现有正确行为：来自同一物理地址的合法新SF/FF，先完整检查寻址、长度及容量，全部通过才可以替换未完成的部分RX（仍不直接覆盖FULL）。不同地址的功能SF不抢占正在接收的物理事务，非法新帧也不破坏原事务；这属于本产品单link策略，不声称ISO标准统一规定。候选2实际在FF超容量时仅RX IDLE且物理合法请求发overflow FC；RX INPROGRESS直接拒绝并保持旧帧/长度/SN/BS/结果/时限，FULL也不覆盖。永久fixture证明旧合法CF可完成原SDU（候选1红、候选2绿）；不重复详细证据，见07专项§5。任何已拒的 FC 都不能授权新 CF；TP1实际在FC明确拒绝时立即中止，不假设未来可重试。未来有限BUSY重试只在TP2新增明确适配结果之后加入。

`IsoTp_Receive` 短目标区不消费，调用者重试足够空间或显式Abort；当前 Uds_Run 使用等大4096B，不会出现正常短区。若未来参数容量不同，先明确一次错误处理并释放该不可能消费的请求，不能因FULL无限重复取用；不得向UDS生成截短请求。目标是通用核心正确，EVB路由已有保护不能成为核心跳过检查的理由。

### TP1-C FC授权、失败与超时先行

当前INPROGRESS合并等待/可发送，导致FC不分时机。TP1可复用 `sendStatus == INPROGRESS && sendBsRemain == 0` 表示合法WAIT_FC资格，无需新增冗余阶段字段；暂时以原提交回调界定状态切换；**此是安全门控而非完成确认闭环**。接收FC仅在真实等待资格/正确端点/完整长度/未超时允许处理，意外midblock FC不更改BS/STmin/WFT/deadline（建议忽略不所属帧，不把其当作本轮wait）。有效CTS更新BS、STmin并清WFT，合法WAIT只在当前等待资格内按现有最多1次限制续期，计数超限结束；OVERFLOW结束，非法FS明确ERROR且不续期。BS=0为不需块限制，不代表STmin=0；后续CTS参数重新尊重。reserved STmin不可默认0；TP1已选参考处理为127ms保守值。真实分离间隔须依TP2确认时间；旧100ms BS超时只在WAIT_FC有效，已获CTS的正常127ms等待不能被误杀。分离时间是允许最早提交间隔，不是严格 `>` 的到期截止；测试0/1/126/127/128ms及续BS授予参数，只测TP1提交时间（非线上确认）。

直接核心处理的deadline先检查再允许FC/CF或发下一段：保留严格 `>` deadline 的等值合同：当前100ms边界100合法，101过期；TP1尚无ISR捕获时标参与核心判定，以实际处理时 `getTimeMs() <= deadline` 仍可处理，`getTimeMs() > deadline` 才结束；真实接收时标判定延到TP3。归一单调时标，不靠调用次数。时限起点暂用当前适配边界；实际产品旧帧及时捕获晚分发的问题不靠扩大deadline，延至TP3原始ISR时标与统一顺序。对于已过deadline的提交，先返回真实TIMEOUT而非发包后刷新；适配提交失败设置错误协议结果（非法公开请求拒绝时保留原有效事务），避免状态ERROR而结果OK。现有默认响应超时100ms和WFT=1保留为候选参数，不能称已实际时序合规。

| TP1单元 | 实际改动（最终11路径见07专项） | 验收合同 |
|---|---|---|
| A 资格/参数 | isotp.c/h；uds.c/h、uds_user.c、uds_elapsed.h、EVB comm.c、uds_elapsed.c及新增独立测试（必要返回值传播） | SF容量哨兵不改；零/NULL/4096/WithId正确失败；空参所有入口不崩溃，最大4095正常；init非ready/错误传播/成功重试 |
| B RX/ID/FULL | isotp.c/h；EVB保留路由及必要取消息错误处理 | 错SF/FF/FC/功能非SF不触发；FULL不被SF/FF/overflow替换；未完成同物理合法SF/FF可替换而功能/非法新帧不能抢占；FC初次及块末明确失败不得交SDU；短dst不消费，足量重试一次成功；Abort FULL后无交旧消息 |
| C 状态/时限 | isotp.c/h | midblock FC不改变授权/计时、非法FS/WAIT上限/CTS参数重授、reserved不为0且无错误BS限制；到界前/等值/超界；仅WAIT_FC超期时拒新授权/无额外CF，已获CTS不受旧BS超时限制；CF发送错误结果，不假称物理完成 |

以上不依赖C3.2，因此允许独立 Host 红绿与双目标编译评审，但不改原厂SDK/reg、CanIf队列或整个UDS。

原33红的TP1验收分母明确：26项应转绿（核心25项、产品fc_queue_full）；5项保留待办红（核心tx_false_done待TP2，产品旧SF/旧RX/旧TX跨代际及fresh_capture_late_dispatch待TP3）；2项原红用例需保留原证据、按明确合同重新断言：midblock WAIT应忽略且无WFT/BS/STmin/deadline副作用，若原已有CF发送资格仍可正常推进；late_poll_cf不把100ms旧BS当所有CF通用N_Cs，已获CTS后不得用BS期限误杀合法STmin，不把此变化算旧缺陷自动转绿。17原正例均保持。另补reserved 127ms、init失败/合法重试、小cap/短目标不消费以及边界100/101的对照。这些是原50场景历史分母；候选1实际观察26应修红转绿+17旧对照，原归档现不可见、不称本轮候选2重跑原50。候选2新增永久套件及最终组合软件验收已完成，详见07专项§5。

## 4. TP2：等待确认后才推进（依赖 C3.2，未批准实施）

保留对象与静态缓冲，用少量清晰状态区分真正等待、部分已接管、可发和完成。每个诊断端点只允许一个已提交在途N_PDU，普通DBC仍走原队列合同。具体tracked send/poll token API在C3.2依据C3.1结果另审，不能在TP先发明一套假的确认适配；若C3.1证据不足，暂停TP2，不把时间延迟当确认。

```text
TX IDLE -> FRAME_PENDING(SF/FF/CF) -> WAIT_CONFIRM(token)
              BUSY -> 保留同一帧/请求deadline -> 有限前台重试
              REJECT/TIMEOUT/UNKNOWN -> ERROR（不盲重放）
              WAIT_CONFIRM 完成:
                 SF/末CF -> DONE
                 FF或块尾CF且仍有数据 -> WAIT_FC
                 非块尾CF -> WAIT_STMIN -> 下一CF
                 有效CTS -> WAIT_STMIN（首个CF按已选规则）
                 WAIT -> WAIT_FC（有限）
                 OVERFLOW/非法或已超时 -> ERROR

RX IDLE -> SF FULL
        -> FF解析并取得存储 -> FC_PENDING -> WAIT_CONFIRM(FC)
                                    确认 -> WAIT_CF
                WAIT_CF -> 合法CF且仍欠/块未尽 -> WAIT_CF
                        -> 合法CF且BS到界/仍欠 -> FC_PENDING
                        -> 最后CF -> FULL -> release
                         失败/超时/不再拥有 -> ABORT
```

SF不因accepted返回IDLE/DONE；FF不因入队启动N_Bs；CF在真正确认后才推进offset/SN/BS，失败/UNKNOWN不能以同序号盲重发。FC只有确认后才允许正常CF进入接收；真正合法的极快CF/FC可能先进入RX队列，而前台还未观察确认，正确顺序是先观察确认→再按ISR时间戳处理有效帧→最后超时。必要时维护同端点唯一短等待状态，不能看到一帧就猜旧发送完成或无界等待。队满仅在未被接受时可保同一帧有限重试；一旦接受后不能重复排。

| 时间合同 | 起点/用途 |
|---|---|
| N_As/N_Ar | TX/FC请求发起→控制器确认；队列与硬件忙占用预算，超时未知/终止 |
| N_Bs | 已确认 FF 或BS尾CF后等待有效FC，WAIT按限定次数和预算重新等待 |
| N_Cr | CTS已确认→首CF；后续合法CF以真实接收时间刷新，块边界回到FC_PENDING；失败不授权 |
| STmin | 已确认前一CF后才等下一CF；STmin=0也须确认。非零若只能用1ms原始tick，保守ceil(ms)+1 tick，除非精确时间证明可更小；保留值按127ms候选政策，不复用100ms BS deadline将其提前失败 |

确认不是某个tester应用收到，时间戳/清除旧flag不能单独证明物理故障次数。仍须尊重C3.1正常ACK窄阳性与SDK Abort不确定、硬件已在途可能继续线上，任何UNKNOWN均不盲重发。TP2预计只修改isotp.c/h及C3.2真实适配接口（CanIf/产品comm必要改动，不新建路由层），UDS如需要区分传输结果只加最小转交，不开其他服务。独立用伪时钟/真timed observation测试零/非零STmin、微秒编码1ms量化、快速合法FC早入队、确认后offset、SF/FF/CF/FC失败、token重用、BS0/1/8、SN回卷、WFT、无重复帧、有界忙/超时；保留原帧编码对照。

## 5. TP3：产品诊断绑定、原始时间与代际

现有 EVB `comm_diag_receive` 丢弃 received_ms，status只检查bus_off/status_error，有些短故障在前台已恢复ACTIVE。CanIf已拥有每通道已观察 `bus_off_generation` 和 `rx_drop`，不再复制平台状态表。诊断实例记本路代际/丢帧观察及本次事务，发现变化时先使旧TX/RX/FULL/软件待发资格无效，再通过诊断精确route fence跳过已积压旧帧；不无条件清本路所有DBC队列。RX丢帧变化在活动诊断中保守终止，其他口不能影响本口事务。RX fence覆盖的是已经观察到的软件积压，不保证真实物理旧帧延迟后能区分同地址新会话；没有固定延时猜测物理取消。

前台顺序：按实际 elapsed 及原始单调时标推进本轮；先同步本路状态/代际、读取TX确认，再分发有效RX（原捕获tick有效且在deadline内），最后检查timeout与发送进度。对于 tick99 进队而101分发的合法CF，应以99判定及时，若状态已确认并仍属于本事务；对于真实迟到、队列旧代际、未知完成或过期，不能误授权。若前台确认观察滞后于实际完成，使用已验证的控制器/接收证据，不人为倒推精确线级完成时刻。当前每个诊断路由都会跑Uds_Run、主前台也poll，重整到唯一前台状态推进后再消费完整SDU，避免本轮两次做同一动作、先timeout后RX。原先必要快速消费仍保持有界（一个FULL，不引入新队列）。

| TP3预计文件 | 保留与验收 |
|---|---|
| src/tasks/cvm0146_evb/comm.c / canif_cfg.c（仅必要绑定） | 精确物理/功能标准路由、普通FIFO诊断优先一致，不改变DBC/rte生成内容；TP3剩余4产品红例逐项绿（旧SF、旧RX、旧TX跨代际；及时捕获晚分发），TP1已解决FC满失败作为回归项，功能FF等5对照继续绿 |
| isotp.c/h / uds.c（仅时间戳和调度交接） | core无CanIf依赖，用适配参数传时标/完成身份；完整SDU、P2/S3不在本阶段重写；真实TP错误不生成假NRC |
| tests（独立核心与真实EVB适配） | 双路扰动/其他口隔离、rxdrop活动中止、同代际回卷、队满及旧路由fence、更严格计时/晚到、不同地址误投；普通产品表与DBC/RTE原测试不退化 |

EVB静态主要区仍为 RX4096 + TX512 + UDS payload4096 =8704B，不先缩、零拷贝或复制缓存；当前配置recv最大有效4095，send实际≤512。后续以真实最大DID请求/响应及是否跨产品复用评估空间；诊断关闭不能无理由静态分配未用实例。每阶段独立 MAP Code/RO/RW/ZI、结构布局/栈和前台成本；不新增线程、队列或普通每帧字段。配置工具仅负责已有端点、保留ID和静态预算，不从DBC直接生成状态机或诊断权限。

## 6. 验收顺序及停线条件

| 阶段 | 真正交付门 | 证据状态 |
|---|---|---|
| TP1-A/B/C | 核心25旧红待转绿、12原对照保留、1待TP2、2按正确合同替代断言；产品FC队满失败1项待转绿，合计26待绿/5后置/2替代，17原对照保留。修改组以实际主源独立审功能与coding/Doxygen；目标EVB/TurnLamp原生配置构建已验；其他诊断开关/Shell组合尚未覆盖；物理确认和产品capture未闭合 | TP1候选2实现；功能/规范双审及Host43/43、DBC36/36、双原生目标0/0；无板验 |
| TP2 | C3.1 反例、C3.2可靠确认/token合同签收后，才可实现完成状态及时间；确认失败/未知不得推进，有限BUSY | 未满足前置条件 |
| TP3 | Host/模拟产品实际绑定剩余4红、TP1已解决FC队满回归、5正常对照，完整Host/DBC严格生成回归、双原生目标、资源预算、单前台顺序及旧帧边界；当前没有真实产品，不以EVB模拟宣称量产产品验证 | 设计待审 |
| TP线级专项（后续可选） | 若另获批准，可在隔离EVB模拟实际线字节SF/FF/CF/FC、BS/STmin最小间隔及上下限、CAN1业务扰动，单独安全门禁；当前无真实产品，不能宣称产品实板合格，CAN2/3未接线 | 本阶段不实施真实产品板测 |

每步明确缺陷→原版复现→最小实现→代码与Doxygen独审→独立功能/回归→证据归档。同版冻结输入、保原用户注释、原build不改；不放宽任何严格生成门禁。按实际阶段单元分组提交，不把0x27、2E、UDS服务扩展、Boot/AB或未获批SDK补丁混进TP。TP1实施已获准，其他具体实现与实板风险仍须按各自门禁确认；不是对TP2/TP3的提前批准。

## 附录 A：源与验证入口（现有源码与阶段验收入口）

- [现有 core](../../../src/mid/isotp/isotp.c)、[现有头](../../../src/mid/isotp/isotp.h)、[EVB诊断绑定](../../../src/tasks/cvm0146_evb/comm.c)、[CanIf](../../../src/mid/canif/canif.c)、[UDS内核](../../../src/mid/uds/stack/uds.c)。
- [CAN收口](../../07-评审与验证/通信验收/CAN链路收口验收.md)、[C3.1证据](../../07-评审与验证/通信验收/C3-1-发送完成语义验证.md)、[ISO-TP与UDS演进路线](../../06-开发与交付/诊断通信/ISO-TP与UDS演进路线.md)、[TP1评审与验证](../../07-评审与验证/通信验收/ISO-TP-TP1评审与验证.md)。
- 当前独立核心复现：本地受控证据 review.c SHA-256 `e55e2646321c830c6a9eb13ab5d3a0db5396482c84ab684bdb05b35190c0e87a`，result.json `54943e09f6e19db60f9c2c6f6c3eb24eb3788a5b3e897081b2d47bf889fcc2eb`及40个逐进程结果；产品复现 result.json `244192b9ae16429943156efbf52eaa148bbef6050cef8afadf9eb80f5d8cebb9`，10进程。历史原始归档现不可见，不将旧日志计入候选2新复跑。新永久测试、完整组合软件验收及证据SHA见正式07专项§5。

## 附录 B：参考实现与取舍（实读本地源，仅借设计）

| 对照源码 | 可取 | 不适合直接照搬 |
|---|---|---|
| XMen/BSWCode/CanTp/src/CanTp_Internal.c:115–151,201–258；CanTp.c:1937–1974,2026–2077,1810–1837 | DLC/SF/FF声明长度、容量前置与功能FF限制 | CAN FD长FF、动态寻址、PduR和缓存接口层；现有caller缓冲足够 |
| XMen同源 CanTp.c:584–688,1006–1049,1362–1435,2190–2266 | FC提交状态明确、FC确认后才N_Cr、FF/CF确认后WAIT_FC、仅在WAIT_FC解析FC、有限等待 | 不移植AUTOSAR完整层；FC首帧参数处理和具体标准版本需审查 |
| as-master/infras/communication/CanTp/CanTp.c:434–494,202–269,498–564,573–647,656–720,766–838,1053–1098 | WAIT_FC限制、WFT计数上限、同帧有限pending重试、Main超时先行 | :366–370/441–451提前CF/FC假本次本地发送确认；:467,751–754原始STmin直接换等待、只首FC参数更新风险，不照搬；其tools/libraries/isotp/src/isotp_can.cpp:217–243目标短区错误仍消费、v2 :74–83忽略rxSize也不取 |
| zephyr/zephyr/subsys/canbus/isotp/isotp.c:422–459,499–555,831–862,875–881,1073–1085 | SF声明长度不超过实际DLC所含载荷、CF长度与SN、WAIT_FC、CTS/WAIT/OVFLW/非法FS明确、保留STmin按127ms的候选策略 | :322–324 SEND_FC后不检查返回即进入WAIT_CF/:1094–1097 FF失败可能仍启动等待；部分时限从提交起；:771–792 TX回调错误处理亦不能当可靠真实确认保证，不复制其线程/缓冲布局 |
| iso14229-main/iso14229.c:4354–4357 | SF长度先与RX容量比，明确溢出 | :4253–4267长FF不引入；:4583–4643 FULL覆盖，:4621/:4639/:4684忽略FC结果，:4691–4731宽FC资格，:4764–4772短buf消费、:4909–4939先发送后查超时等不学；合并文件不是可直接替换UFM的完整设计 |

