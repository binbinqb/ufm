# DBC-01 信号数据所有权与 APP 接口详细设计

**状态　设计草案，2026-12-29。** 现状以 [DBC-00 架构评审](../../07-评审与验证/通信验收/DBC-00-从报文到应用接口的架构评审.md) 和当前产品源码为准。本文细化 [DbcComm 与 RTE 增量设计](DbcComm-RTE设计.md) 的 R2、R3。本文保留原设计提案。EvbActuatorCmd 接收组已按 [DBC-02 接收组试点](../../07-评审与验证/通信验收/DBC-02-EvbActuatorCmd接收组试点.md) 实施，周期发送组已完成 [DBC-03 EvbActuatorState](../../07-评审与验证/通信验收/DBC-03-EvbActuatorState发送组试点.md) 试点及独立 EVB 台架验收。该试点的独占组成员只保留读取入口；其他产品和未入组字段不变。

## 1. 定位与边界

APP 应能从一次调用拿到同一批被接受的命令，独立判断权限和业务条件，再提交一份完整状态。通信侧保留报文身份、编码、收发调度和时效。首个实施单元只建议做 CVM0146 EVB 的执行器命令组读取。周期写组、事件接口和其他产品分开验收。

| 应用需要 | 首选入口 | 结果说明 |
|---|---|---|
| 同时使用三路负载和闪烁参数 | 拟新增 app_signal_read_actuator_cmd | 一个快照和一份报文状态 |
| 单独判断测试仪权限 | 保留 app_signal_read_tester_authority | 授权来源独立判新鲜度 |
| 发布一条周期状态 | 拟新增 app_signal_write_lamp_state | 完整业务值已提交，下一次到期才打包 |
| 记录一次按键边沿 | 保留 demo_event 的显式请求语义 | 本次请求获软件受理或被拒绝 |
| 单独读取某项供诊断 | 保留现有 app_signal_read_* | 按方向解释 valid，调用方核对返回值 |

**一致性范围**是一次前台调用内的一条已发布报文。当前 ISR 只交接帧，产品前台顺序执行接收、决策和发送。组读取使用调用方对象，不增加第二份常驻 RX 缓冲。以后若引入抢占式发布，须重新定义同步方式。

## 2. 一次完整走查

### 2.1 EVB 三路负载命令

下例使用当前 EVB 的 DBC、启用诊断的生成矩阵和拟议组读取接口。假设刚完成初始化，S2 松开，通信已启用。时间为构造的毫秒时钟，字节按线上次序排列。

| 时刻 | 输入或动作 | 数据到达的位置 |
|---|---|---|
| 990 ms | CAN1 标准帧 0x251，DLC 1，数据 10 | MB1 接收 TesterHeartbeat，Authority 为 TESTER，时效 600 ms |
| 1000 ms | CAN0 标准帧 0x100，DLC 8，数据 49 07 F4 01 FA 00 00 00 | MB2 接收 EvbActuatorCmd，CanIf 连同接收时间交给前台 |
| 1005 ms | comm_rx_run 先推进旧报文时效，再分发积压帧 | CAN0 的 DbcComm RX 槽 0 收到年龄 5 ms 的命令，超时为 200 ms |
| 1005 ms | 绑定在局部 raw 中解包、检查 9 个字段，成功后发布 7 个业务值 | 状态为 valid=true、generation=1、updated_ms=1000 |
| 1005 ms | 前台读取命令组，再独立读取测试授权 | 总使能 ON，三路为 ON、BLINK、OFF，计数 7，周期 500 ms，亮灯 250 ms |
| 1005 ms | APP 计算 1005 % 500 = 5，当前处于亮灯区间，负载 0 经过本地逻辑 | 三路目标依次为开、开、关；本轮结束后进入发送调度 |

CAN0 第一个字节 0x49 的低六位依次给三路请求，第 6 位为总使能。小端字节 F4 01 和 FA 00 分别表示 500 和 250。硬件邮箱和软件槽号来自两套表。关闭诊断时此配置的 0x100 位于 MB0，APP 调用保持一致。

### 2.2 Body Demo 一次按键事件

在 1000 ms 按下 S2，假设本次发生序号为 7。业务载荷为 S2、PRESS、7、1000 ms。按当前 CAN0 的 ButtonEvent 定义，标准 ID 0x181，DLC 6，字节为 04 07 E8 03 00 00。产品先形成完整事件，再显式请求一次发送。CanIf 接受后，本次提交结束。后续状态回读由独立反馈路径提供。

## 3. 状态机与处理顺序

### 3.1 接收

~~~text
app_signal_init → 未发布，valid=false
                    │
                    │ 通道已启用、整帧新鲜且通过校验
                    ▼
             已发布，valid=true  ←── 后续合格帧，更新时刻和代次
                    │
                    ├── 拒收帧 → 保留原状态，原截止时间继续生效
                    ├── 到期   → 失效，valid=false
                    └── 禁收或门面重初始化 → 失效，等待重新启用
                                      │
                        当前边界之后的新合格帧 → 已发布
~~~

- DbcComm 持有每条报文的接收年龄与超时。年龄达到超时值即拒收；timeout_ms 为 0 的报文沿用关闭超时检测的语义。
- 先解包到临时对象，检查整帧，再写入映射字段，最后发布共享状态。回调返回后才允许 APP 读取。读接口本身不推进时间。
- 每接受一帧，代次加一，即使字节完全相同。同轮处理多帧时组读取交付最后一份合格值。必须保留的边沿或授权中断由专用事件或产品历史记录承接。
- 失效清 valid，保留最后发布时刻和代次供诊断。显式 app_signal_init 重置存储和历史。门面重初始化须先撤销旧有效性，重新开启后按接收边界接纳新帧。

### 3.2 周期状态与事件

~~~text
周期组  → 局部校验全部通过 → 写入本轮业务快照 → 到期重新取值并打包
        └ 校验失败 → 不提交任何字段                ├ BUSY    → 10 ms 后重取
                                                  ├ OFFLINE → 50 ms 后重取
                                                  └ 受理或编码失败 → 结束本次计划

事件    → 冻结本次边沿 → 整组检查 → 显式提交一次 → 软件受理
        └ 任一步失败 → 本次拒绝，不自动重发，不覆盖下一次边沿
~~~

周期重试间隔来自当前 DbcComm。写组失败与打包失败是两个阶段。对新写组，未通过校验时保留上次完整提交值，写接口返回失败。后续是否允许继续发送旧值，必须由产品按报文明确；未有策略时不迁移该 TX 组。保留旧值不自动证明它仍可对外发布。

## 4. 接口与数据所有权

### 4.1 谁决定值，谁保存值

| 数据 | 唯一写入者 | 生命周期及读者 |
|---|---|---|
| 帧、时间戳、队列位置 | CanIf 按 ISR 生产、前台消费交接 | 接收回调借用帧至返回，APP 不持有帧地址 |
| 原始字段临时对象 | 生成绑定调用 codec | 本次解包或打包，字段校验完成前不发布 |
| 历史 raw 镜像 | 现有生成绑定及已登记的未绑定字段来源 | RX 表示最近接受值，TX 表示最近成功编码值。删减前逐帧查外部读者 |
| RX 年龄、是否超时、周期挂起与重试 | DbcComm | 静态报文槽，前台推进。RTE 不再另计超时 |
| RX 业务字段及共享状态 | 生成的接收、失效函数 | rte_store 跨轮保存。APP 只取副本 |
| 权限、模式、等待新命令的基线 | 产品与 APP 各持有自己的策略状态 | APP 依照授权与新鲜度组合决策 |
| TX 业务值 | 每个字段唯一具名生产者，经生成写接口提交 | 周期使用最近完整提交；事件只使用本次冻结的输入 |
| 输出请求、应用结果、引脚反馈 | 分别由 APP、板级执行路径、采样路径提供 | 由发布函数汇总，任何一项都不能用另一项冒充 |

每个输出字段需区分**原始来源**和**提交者**。例如灯光回读来自板级，demo_publish 负责汇总提交。汇总不赋予它改写板级事实的权限。收发两侧的 raw 仅在有真实用途时保留；临时整帧检查、队列复制和接收边界继续保留。

### 4.2 R2 接收字段表

以下位号按 CAN0 的 EvbActuatorCmd 小端定义。业务类型沿用当前模型，首轮不缩窄。

| 线字段 | 起始位 / 长度 | 建议组成员和类型 | 处理 |
|---|---|---|---|
| Load0Request | 0 / 2 | load0_request，rte_load_request_t | OFF、ON、BLINK、INVALID |
| Load1Request | 2 / 2 | load1_request，同上 | 仅影响本路 |
| Load2Request | 4 / 2 | load2_request，同上 | 仅影响本路 |
| OutputsEnabled | 6 / 1 | outputs_enabled，app_outputs_enabled_t | 产品总使能 |
| CmdCounter | 8 / 8 | cmd_counter，uint32_t | 范围 0～255，仅交付协议值 |
| BlinkPeriodMs | 16 / 16 | blink_period_ms，uint32_t | 100～10000 ms |
| BlinkOnMs | 32 / 16 | blink_on_ms，uint32_t | 50～5000 ms |
| CmdChecksum | 48 / 8 | 不生成 APP 成员 | 保留现有线字段检查，未实现校验算法 |
| ControlMode | 56 / 2 | 不生成 APP 成员 | 保留现有范围检查，不新增模式策略 |

CAN1 的 tester_authority 单独读取，类型为 app_tester_authority_t。命令的 200 ms 与授权的 600 ms 分开判定。CmdCounter、RTE 的 generation、CanSM 通信轮次各自独立。

### 4.3 APP 接口合同

以下是拟生成的签名和调用示意，尚未写入工程。业务类型由 rte_types.h 或现有 APP 类型头提供，入口放在 app_signals.h。APP 依赖业务类型与单位，通道号、ID、DLC、邮箱号留在绑定层。

~~~c
bool app_signal_read_actuator_cmd(app_actuator_cmd_t *out,
                                  app_signal_status_t *status);
bool app_signal_write_lamp_state(const app_lamp_state_t *value);
~~~

**组读取**仅限前台。out 指向调用方可写对象，status 可为 NULL。两对象互不重叠，函数不留存指针。返回结果按下表解释。

| 条件 | 返回 | out | 非空 status |
|---|---|---|---|
| out 为空 | false | 无写入 | 保持原样 |
| 从未发布 | false | 保持原样 | valid=false，代次与时间为 0 |
| 超时或禁收 | false | 保持原样 | valid=false，最后的代次和时间保留 |
| 本轮有效 | true | 一次填充全部 7 个字段 | 对应同一发布批次 |
| 有效帧中某路为 INVALID | true | 保留该路 INVALID | 报文仍有效 |

现有单信号读取在返回 false 时仍可能填写历史值。保持其既有 ABI 与行为，新组读取按上表执行。代次和时间是 uint32_t，允许回绕到 0。需要判断是否曾接收时使用单独的历史事实。跨重初始化应重建授权基线。

~~~c
app_actuator_cmd_t cmd;
app_tester_authority_t authority;
bool remote_enabled = false;

if (app_signal_read_actuator_cmd(&cmd, NULL)) {
    if (cmd.outputs_enabled == APP_OUTPUTS_ENABLED_ON) {
        if (app_signal_read_tester_authority(&authority, NULL))
            remote_enabled = authority == APP_TESTER_AUTHORITY_TESTER;
    }
}
~~~

实际迁移时在 remote_enabled 为真后计算三路远程量。无论远程是否可用，都继续执行 bcm_lamp_step 的 S2 本地处理。单独授权更新不改变命令代次。Body Demo 的授权恢复还要求新命令，保留该产品独有的历史与等待规则。

**周期组写入**仅限唯一发布者在前台调用。value 仅借用至返回。空指针、非法枚举、越界、非有限数或转换失败统一返回 false，不改字段、有效性或更新时间。成功时一次发布全部业务值，不触发发送。将校验放在任何 store 写入之前，避免逐个调用会立即落库的旧 setter。完整状态模式逐字段使用同一次前台时刻；仅有效位模式保持原有零时间和零代次语义。

**事件提交**首轮保留 demo_event 入口及一次尝试规则。Body Demo 已按 [DBC-04 ButtonEvent 事件组与发送请求](../../07-评审与验证/通信验收/DBC-04-ButtonEvent事件组与发送请求.md) 实施。以局部事件构造完整载荷，先校验后显式请求。失败不推进“已受理”统计。发生序号由事件源按边沿产生，软件拒绝也可能出现序号间隔。事件受理、硬件发送完成、对端收到分别记录，当前只具备第一项的返回依据。

### 4.4 R3 发送组示范

Body Demo 的 LampState 位于 CAN0，0x180，DLC 6，周期 50 ms。以下 16 个字段仅作下一步所有权样板。

| 字段 | 现有来源 | 提交者与语义 |
|---|---|---|
| RedRequest、GreenRequest、BlueRequest | s->lamp[0..2] | demo_publish 交付 APP 请求 |
| RedApplied、GreenApplied、BlueApplied | io->applied[0..2] | 板级记录的应用结果 |
| RedPad、GreenPad、BluePad | io->pad[0..2] | 板级引脚采样 |
| ControlSource、CommandQuality、Authority | s->lamp_source、lamp_quality、authority | APP 判定的来源、时效与授权 |
| TagValid、CommandTag、GenerationLow | s->tag_valid、tag、generation | 保留有效标志和当前低位编码 |
| Can0Online | comm_port_state(0) | 通道在线状态，不能作为发送成功证明 |

四个事件字段 ButtonId、Action、OccurrenceSeq、AtMs 来自同一次边沿，组成独立事件。对部分映射的 TX，未绑定字段须明确来源或协议常量。全绑定字段由业务快照覆盖，直接写 raw 不能取得这些字段的控制权。

### 4.5 配置归属和生成规则

| 输入或产物 | 提议职责 |
|---|---|
| DBC | 报文身份、布局、比例、单位、线码范围 |
| 工程 JSON | 使能、方向、超时、周期、硬件通道 |
| signals.json 同类模型 | 稳定业务名、类型、单位、默认值、状态模式及具名组成员 |
| bindings.json 同类映射 | 业务字段到通道、报文和线字段的映射，未发布字段的处置 |
| 生成计划 | 校验来源、生成组类型与访问函数，复用现有报文状态和 store |
| APP 产品代码 | 具名生产者、策略与调用顺序，显式处理写失败 |

建议在现有业务模型增加以下可选片段。仅展示草案，当前工具尚未实现该键。单个组的实际方向和来源由绑定交叉验证。

~~~json
{
  "groups": {
    "actuator_cmd": {
      "direction": "in",
      "members": [
        "load0_request", "load1_request", "load2_request",
        "outputs_enabled", "cmd_counter", "blink_period_ms", "blink_on_ms"
      ]
    }
  }
}
~~~

1. 组名与成员按生成后的 C 标识符检查冲突。拒绝空组、缺失成员、重复成员、方向不一致、跨报文或跨状态来源。
2. RX 组只能引用同一已映射报文，状态引用其现有 status_member。enum_group 仅共享枚举定义，不构成报文一致性组。
3. TX 组须显式登记唯一提交者，周期组另需失败策略。组写和散写不能同时取得同一字段的生产权。生成器能查配置冲突，实际 C 调用者还须通过调用点审查核实。
4. 没有组声明的旧工程保持原生成路径。只在选择组的工程生成接口。仅 RX 组和未入组信号保留原单信号访问；TX 组成员只保留单信号读取，组写是唯一提交边界。不改原生 codec。
5. 替换 DBC 后重新核对类型、单位、比例、枚举和成员来源。仅 ID 或布局变化时保留业务接口；含义变化必须要求重新映射，不能按同名自动通过。

## 5. 失败语义与验收反例

| 输入或故障 | 预期结果 | 要捕获的错误 |
|---|---|---|
| 1000 ms 收到命令，1199 ms 分发 | 接受，剩余 1 ms | 以出队时间重新计算完整时效 |
| 同一帧到 1200 ms 才首次分发 | 拒收，旧状态按原截止点失效 | 过期报文复活 |
| 前一帧有效，下一帧 DLC 错或周期为 99 ms | 原值、时标、代次不变，原超时继续推进 | 半帧发布或续时 |
| 47 08 F4 01 FA 00 00 00，授权有效、S2 松开 | 组有效，负载 0 远程 OFF，负载 1 ON，负载 2 OFF | 一路 INVALID 使其他合法路失效 |
| 亮灯时间等于周期 | BLINK 路按现行规则关闭，常亮路照常判定 | 把 APP 交叉条件变成整帧拒收 |
| 授权在 990 ms 更新，1590 ms 到期，命令仍新鲜 | 远程失权，S2 本地路径仍运行 | 混用两条报文的有效状态 |
| 禁收后重开、门面重新初始化、计时跨零 | 旧队列不恢复权限，时差按无符号计算 | 用代次 0 或时间 0 判断从未接收 |
| 同一轮先 DENY 后 ALLOW | Body Demo 保留间断事实，按产品规则等待新命令 | 只读最终授权绕过重新授权条件 |
| 周期组中间字段越界 | 整组拒绝，原完整快照不变，发布者处理失败 | 新旧字段混合或冒充新状态 |
| 事件第二字段失败、队列满或离线 | 当次不重放，下一次边沿独立处理 | 上次载荷混入新事件 |

## 6. 证据与实施门槛

| 已实现或已核对 | 设计目标 | 本轮未验证 |
|---|---|---|
| EVB 已生成整帧检查、七个值与一份共享 RX 状态 | R2 仅生成并迁移一个具名组读取 | 组接口编译、故障注入及运行结果 |
| EVB 0x180 已完成具名周期 TX 组，预校验全部 7 个字段；Body Demo 0x181 经 demo_event 一次请求完整事件 | R3 周期组先按产品合同独占提交，其他报文按需采用 | 其他产品迁移和实体按键路径 |
| 已用现有 DBC 离线核对两条命令、授权和按键事件字节 | 保存为后续黄金向量 | 目标端编码与实板总线结果 |
| 当前为单前台、静态分配；DBC-03 相同 EVB 预设 ROM +240 B、RAM 不变 | 不新增常驻组缓存，按实际产物比较资源 | 最坏调用栈与多任务并发 |

R2 退出条件为同一输入下组读与旧路径的有效数据及控制结果一致，错误路径符合第 5 节，原有诊断和其他产品生成一致性通过。分别核对正常枚举与短枚举，记录目标 MAP 和栈用量。R2 不顺带启用 TX 策略、端到端校验或新硬件功能。R3 本期试点的 Host、AC6 及独立 EVB CAN 抓包证据见 DBC-03，仍不代表实际带载故障、S2 人工操作或所有产品配置已通过。

## 附录 A　术语

- **组快照**　前台一次读取的同批业务值，归调用者持有。
- **有效**　RX 指成功发布且仍在有效期。TX 的有效位只说明业务值状态。
- **受理**　软件发送入口接受请求，具体提交层级由接口合同说明。
- **轮次**　通道生命周期边界，与报文代次、协议计数分别维护。

## 附录 B　外部对照与取舍

| 依据 | 核对内容 | 在本设计中的取舍 |
|---|---|---|
| [AUTOSAR COM R24-11 §7 信号组](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_COM.pdf#page=68) | 组与 PDU 数据的一致交接 | 按一个发布来源建立组，明确整组提交边界 |
| [AUTOSAR RTE R24-11，Rte_IRead](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_RTE.pdf#page=761) | 隐式读取与 runnable 访问范围、初始值 | 当前采用显式组读取，只承诺单次调用的一致性，不声明完整 runnable 隐式通信语义 |
| classic-platform，communication/Com/src/Com_Com.c 第 555～628 行 | Com_SendSignalGroup 与 Com_ReceiveSignalGroup 在保护区内交接影子缓冲 | 借鉴交接边界。当前单前台先复用 store，不新增全局影子对象 |
| AutoAS，infras/communication/Com/Com.c 第 524～550 行 | 组收发按相反方向复制配置的定长字节块 | 显式区分读组与写组，业务类型逐字段转换，不按 C 结构内存布局发 CAN |
| OpenBSW，libs/bsw/cpp2can/include/can/canframes/CANFrame.h | 帧对象提供 ID、长度和载荷访问 | 帧细节停留在通信侧，APP 只见业务值 |
| cantools，database/can/c_source.py 的范围、pack 与 unpack 生成函数 | 线码操作与生成模型分离 | 保留原生生成代码；组访问放在自有模板 |

## 附录 C　精确索引

- [DBC-00 评审](../../07-评审与验证/通信验收/DBC-00-从报文到应用接口的架构评审.md) · [信号层系统设计](../../02-系统设计/UFM信号层与RTE详细设计.md)
- [EVB 工程配置](../../../src/tasks/cvm0146_evb/config/cvm0146_evb.json) · [信号定义](../../../src/tasks/cvm0146_evb/config/cvm0146_evb_signals.json) · [绑定](../../../src/tasks/cvm0146_evb/config/cvm0146_evb_bindings.json)
- [前台调度](../../../src/tasks/cvm0146_evb/cvm0146_evb.c) · [负载应用](../../../src/tasks/cvm0146_evb/evb_load_requests.c) · [接收发布](../../../src/tasks/cvm0146_evb/generated/rte_comm.c) · [接收时效](../../../src/mid/dbc/dbc_rx.c)
- [周期与事件调度](../../../src/mid/dbc/dbc_tx.c) · [Body Demo 发布](../../../project/evb_body_demo/demo_signals.c) · [绑定模板](../../../tools/can_dbc_tools/can_dbc/templates/dbc_binding.c.j2) · [RTE 模型](../../../tools/can_dbc_tools/can_dbc/rte.py)
