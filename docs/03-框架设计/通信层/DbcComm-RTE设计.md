# UFM DbcComm、RTE 与配置生成增量设计

**2026-12-24 · 增量设计（R0已双审签收，R1软件通过并已合入）。** 本篇是当前 DbcComm/RTE v1 的演进设计入口，适用于 TurnLamp 与 CVM0146 EVB。R0 已冻结基线、完成数据与配置审查及现行为复现，[R0 现状验收](../../07-评审与验证/通信验收/R0-DbcComm-RTE现状验收.md)单列真实证据；用户已选择R1保留两报文现有策略，仅优化生成绑定；[R1验收](../../07-评审与验证/通信验收/R1-生成绑定优化验收.md)记录真实软件回归、两目标和实际合入；未上板或Git提交，正式文档待双审。R2 已完成 EVB 试点，R3 已试点周期组和事件组，其他字段及 R4～R6 仍待实施；RTE对象布局、APP/DbcComm策略不变。编码遵循 `docs/04-工程规范/coding.md`；不改厂商 SDK/reg、不引入新的 AUTOSAR 层、动态注册器或运行时配置解释器。现有诊断通信的 C3/TP 后续门槛继续独立维护。

系统级基线见[通信框架](../../02-系统设计/UFM通信框架详细设计.md)、[信号层与RTE](../../02-系统设计/UFM信号层与RTE详细设计.md)及[配置工具与代码生成](../../02-系统设计/UFM配置工具与代码生成详细设计.md)。[产品到报文的通信链](communication.md)仍作为现行分层入口，本篇专注下一轮数据归属与生成链演进，不替代上述文档。

[DBC-00 从报文到应用接口的架构评审](../../07-评审与验证/通信验收/DBC-00-从报文到应用接口的架构评审.md) 补充 Body Demo 的双向数据流、接口风险与 R2 试点条件。

[DBC-01 信号数据所有权与 APP 接口详细设计](DBC-01-信号数据所有权与APP接口详细设计.md) 细化 R2 接收组和 R3 发送组的接口合同、失败语义及验收条件。[DBC-02 接收组试点](../../07-评审与验证/通信验收/DBC-02-EvbActuatorCmd接收组试点.md)记录 R2 实现和验证范围。

[DBC-03 EVB 周期组](../../07-评审与验证/通信验收/DBC-03-EvbActuatorState发送组试点.md) 和 [DBC-04 ButtonEvent 事件组与发送请求](../../07-评审与验证/通信验收/DBC-04-ButtonEvent事件组与发送请求.md) 分别记录周期发布与单次请求的验收边界。

## 1. 目标：输入有来源，值有主人，传输结果不混淆

UFM 是为不同 BCM 产品复用同一套基本行为，而不是实现完整 AUTOSAR。RTE 负责让 APP 看到有类型、有效、可追踪来源的业务数据，不应成为所有底层设备的代理，也不负责通信调度。

~~~text
                         编译期（产品差异）
 DBC ──┐                 ┌─ Codec  .h/.c（cantools）
 通信配置 + 信号模型 ──┼─> 唯一 Plan ─┼─ DBC Binding + RTE .h/.c
 板级能力 ───────────┤                 ├─ CanIf 静态 route / port 描述
 Kconfig 解析结果 ───┘                 └─ CAN filter 需求 / 板级候选报告
                                      ↑
                        人工确认硬件约束，失败不生成

                         运行期（保留现有分层）
 RX: CAN ISR -> CanBuf -> CanIf -> DbcComm -> Binding -> RTE -> APP
 TX: 芯片/APP 当前值 -> RTE/具名只读源 -> Binding -> DbcComm -> CanIf -> CAN
 诊断:                CanIf -> ISO-TP -> UDS （独立地址与状态，不进 DBC）
~~~

| 模块 | 谁拥有状态 | 不能承担的职责 |
|---|---|---|
| CanBuf/CanIf | 帧队列、到达时标、端口代际、路由启用边界和发送受理结果 | 判断信号量纲、灯控制、UDS 服务 |
| DbcComm | 每个活动报文的周期相位、pending/retry、接收超时和 enable | 解释后雾灯/模拟负载功能、修改 APP 状态 |
| Codec | DBC 位布局、signed/Motorola/Intel、比例、枚举及 pack/unpack | 周期调度、业务降级、硬件配置 |
| Binding | 将帧身份和 codec 绑定，完整校验，然后提交业务数据/编码快照 | 持有第二份永远同步的业务全局缓存 |
| RTE | 具名 typed 访问、必要的跨轮保存、同报文的有效性及时间；提供完整组快照 | PWM/ADC/GPIO 驱动、总线仲裁、生产控制规则 |
| APP/板级设备 | 确认业务请求、标定/诊断/输出结果、失效后的降级、安全状态 | 把硬件输入值或入队结果直接宣称为物理反馈 |

RTE 不是必须复制每个信号。**只在生命周期、转换成本或跨轮消费真正需要时存储。** 如果 APP 已持有可信结果且只有单前台、同类型只读访问，就用具名直接取值；数据有效期由原对象保证。不要为了统一而增添一层虚表、通用 getter 注册表或全局信号总线。

## 2. 现有代码真正做了什么

保留三项资产：

1. `src/mid/dbc/dbc_rx.c:35–80,84–134` 已实现接收及时性门控、拆包函数、接受回调及一次性失效通知；用到达时标，而不仅是前台处理时刻。
2. `src/mid/dbc/dbc_tx.c:30–75,79–141` 已按周期运行，普通事件和周期 latest 提交不同；BUSY/OFFLINE 有原重试规则，accepted/invalid 清本次 pending。此次不更换调度器、不新增通用 trigger/min-delay 模式，除非具体报文需要并有独立红测。
3. `tools/can_dbc_tools/can_dbc/project.py:79–172` 已有 Plan、DBC解析、节点角色、消息期望方向及周期/超时；`generator.py:113–210,213–290` 已有绑定检查、cantools与模板输出；`rte.py` 已把业务信号模型与网络字段区分。继承这些，而非重新做一个配置工具。

TurnLamp 现有两个 TX 报文、九个映射字段：CAN0 0x182 TurnLampStatus（100ms，状态/模式/电平/两个诊断有效位，共七字段）与 0x183 TurnLampVoltage（50ms，两路 mV）。它只有发报，不为其生成接收缓存。这是低复杂度第一条迁移链。

~~~text
产品 lamp_signals_publish
    -> app_signal_write_...()     九字段和各自有效位
    -> rte_store（当前值）
周期到期 -> rte_prepare_can0_*() -> 局部 codec 结构体
         -> cantools *_pack -> can0/CanIf
                             └→ 最近一次成功打包 raw 全局
~~~

R0基线先从全局 raw 复制，再以 RTE 字段覆盖；R1已在TL两个完整映射报文消除旧raw复制（`project/turn_lamp/generated/dbc_binding_can0.c:47–64,78–95`），prepare/pack成功后仍回写raw；这三个时刻不同：业务更新 / 打包成功 / CanIf 受理。raw 不能证明总线实际完成。`generated/rte/rte_internal.h:6–26` 目前九个有效位、九个值；`app_signals.c` 仍有逐字段读写；`lamp_signals.c:13–30` 每轮发布全九项。先核实 `comm_signals.c`/Shell/外部读取者是否依赖 raw，不要机械删掉最近打包目录。

当前 TL `rte_prepare_can0_*` 实读值并检查编码范围，但未检查 `rte_store.status_*` 的业务有效位；现 `main.c:41–44` 正常先 publish 再 TX，并不能证明其他发送入口或重初始化下都具备有效值。`lamp_signals.c:13–30` 任一设备通道 NULL 时提前返回，并忽略各 write 返回，尚不能断言九字段发布是完整事务。R0/R1 已在未发布 / 部分发布 / 已发布 / 通道失效条件实测对照现 adapter，区分合法的电压不可用码 UINT16_MAX（0xFFFF 仍可照旧编码发送）、RTE 写入状态、物理测量有效性与未初始化字段。R1 只按确认的发送合同修，不把原先普通周期行为一律改掉。

EVB 是更有代表性的接收路径。`generated/rte_comm.c:9–31` 的 EvbActuatorCmd 在完整报文接受之后写七个已绑定业务量，并更新同组 `generation`、`updated_ms`、`valid`；`evb_load_requests.c:5–75` 独立判断控制授权、输出使能、占空/周期及本地 S2，通过 APP 降级而非通信栈代写 GPIO。线级报文共有九字段，另有 CmdChecksum、ControlMode 未绑定；binding 逐项校验九字段线范围，但不能证明 checksum 算法或 ControlMode 业务策略已经实现。R0 先明确剩余二字段是有意不消费、业务用途或待实现校验 owner，绝不猜算法。保留这种关系，分组读取进一步减少重复判断。跨报文的 TesterAuthority 和 ActuatorCmd 不因两个标志均 true 就保证同时采样，应由 APP 按各自年龄和授权策略判断。

### 2.1 明确待核缺口（先复现，再修）

| 缺口 | 现有依据 | 为什么不是简单“删缓存” |
|---|---|---|
| TX raw 与 RTE 未明确唯一 owner | R0 TL先copy raw再覆盖完整9字段；R1已消除旧raw复制而保留发布值。EVB仍有未映射字段 | 删除 raw 会丢失原约定保留的字段/调试读者；保留 raw 无所有权会传旧值 |
| 生成分多个文件逐个写 | `generator.py:320–337` 先 render 全部并检查覆盖权，但执行逐文件 `write_text` 后逐个删 stale | 中途 I/O 失败能形成新旧混合输出；单文件原子替换不是整套事务 |
| 软件路由与 DBC 仍独立编写 | `src/tasks/cvm0146_evb/canif_cfg.c:28–50,64–84` 手写通道/诊断优先/DBC通配及fence | DBC 更新若遗漏配置可能出现身份冲突或硬件漏收；通配现状与精确过滤提案必须分开 |
| 信号类型安全与组有效性 | 现生成器有范围验证、现有 RTE 共享 RX 状态；APP 可逐字段取值，TX 字段有效性与`rte_prepare`是否检查需逐项核对 | 不能凭单个字段 valid 假定组合法；不能把初值或错误码等价“已接收” |

独立清点当前 EVB 两路 DBC 的 11 个 TX（8 周期、3 事件），存在 15 个未绑定字段：周期字段 StateChecksum、InputCounter、AnalogCounter；EvbDiagResponse 4、EvbFaultRecord 5、EvbButtonEvent 3。生成代码保留 raw 全局、初始化值后打包（见 CAN0 binding 169–193、195–218、258–280；CAN1 binding 214–238），非生成 EVB C/H 尚未发现这些事件字段的生产者。**这不是已发生的线上故障，也不意味这些事件已经发过；它是接口仍允许无人负责的值进入帧的条件性风险。** 不能在新设计中把默认 0 当真实字段或把事件伪装成已实现业务。

## 3. 业务值、RTE API 和组快照

### 3.1 每个具体字段只允许一个写者

在已有 signals.json + bindings.json 所在配置组内表达 owner，不额外建立运行时 registry：

| owner 类型 | 何时选择 | 约束 |
|---|---|---|
| app/source | APP、指定芯片或设备已拥有值 | 唯一具名生产者；单位/类型/有效性明示；只读 getter 或跨轮存储二选一 |
| app event | 事件发生时冻结的载荷 | 事件不生成无主零值；有界排队/失败策略由产品定义 |
| constant/reserved | 协议明确常量、保留位 | 明确 value 与来源，合法范围检查；未使用信号不自动默认 0 |
| counter/checksum | 协议明确计数/校验规则 | 必须定义在哪个承诺时点推进；未知算法/时点拒绝启用，不能猜 |
| raw external | 既有手写生产者明确持有未映射字段 | 过渡兼容，禁止多个隐式写者；带 ready/组提交合同，按产品需求迁移 |
| off | 报文或事件当前不启用 | 不生成可被调度的发送入口；现周期报文不可静默禁用，需产品确认 |

选择原则：九项 TL 先核唯一写者和 raw 调试读者；若 snapshot 重复存储没有实际收益，不删除。EVB 三个周期字段必须先确定语义或当前兼容策略；未经确认既不把 0 固定为协议值，也不随意停掉周期报文。三条事件若缺 owner，严格模板不生成活动发送资格；需要时在具体产品中一次定义完整事件载荷。

### 3.2 API 保持具名、类型可见

现有 `app_signal_read_*` / `app_signal_write_*` 保持作为轻量 Rte_Read/Write 等价语义，不为命名重做一遍。迁移第一步保留现有符号，按需新增具名分组接口；下面为候选接口示意，不是当前代码：

~~~text
Read(field, &value, &status) -> bool（有效才可作为合法输入）
ReadActuatorCmd(&group, &status) -> bool（同报文一致快照）
Write/app source -> 由唯一写者更新，函数不偷偷触发发送
PrepareTurnLampStatus(&local_raw) -> bool（组内完整验证）
~~~

- 单前台读同一个已发布对象；读取失败，调用者不得消费旧输出。过渡期现有 read 即便返回 false 仍填值也必须尊重返回值；不同时破坏接口与调用者。
- 同一条报文共享一个 `valid/updated_ms/generation` 状态：valid 表示传输层已接受且尚新鲜，不等于每个字段业务可用。协议允许的 invalid 值由业务解释或按需提供单字段 quality；不要默认新增全局质量对象，也不能把所有业务字段默认为有独立时间戳。现 EVB Load0Request=3 (RTE_LOAD_REQUEST_INVALID) 是合法线码，整组仍可 valid=true，APP 仅令该路 OFF、其他合法路仍可使用（还需授权满足）。
- `generation` 表示已接受发布批次，不是物理报文计数或 CAN Bus-Off 代际。
- 直读不复制只限明确对象生命周期、同一个前台执行上下文、无需跨轮、单位转换规则可证明；中断/DMA写者必须先通过设备层完成稳定快照，不读取正在写入的值。
- 当前单前台无需锁、SchM、全局 epoch 或双缓冲。若未来引入 RTOS，重新定义发布同步，不预先引入线程。

### 3.3 RX：全帧校验后发布一次

~~~text
RESET / DISABLED（never/invalid）
          │ enable + 新鲜符合匹配的帧
          ▼
ID/IDE/RTR/DLC/年龄校验 → unpack 到局部 raw
                           ├─失败/非法转换→ 拒绝；不写业务数据、不刷新期限
                           ▼
                     校验全组字段/量纲/特殊码
                           ├─协议拒收→ 保留旧值/旧时标
                           └─协议明确有效的 invalid code→ 按产品映射失效质量
                           ▼
                       一次提交数据组+状态
                           │ 合法再次接受：刷新时间与代次
                           │ 超时/Disable/受支持的门面重初始化：valid=false
                           ▼
                  APP 读取状态并执行自己的降级
~~~

不能把“协议允许的无效码”当解析错误：合法 invalid 仍更新组接收证据与新鲜度，相应字段业务质量不可用；无其他理由不使整组及其他合法字段失效，也不偷偷替换成正常 0。非法 frame 不续 freshness；刚好达到超时时限视为失效（当前 `ageMs >= timeout_ms`）；时间计算保持无符号回卷及前台接收时间模型。收到重复合法帧可刷新接收时限，但 APP 事件去重/计数另按协议；不将最后值覆盖事件队列。

当前生成门面 `dbc_bindings.c:47–66` 在重初始化时先 EnableRx(false) 撤销旧发布；`DbcComm_Init` 自身仅清内部状态、不通知 RTE。验收先走产品支持的门面，若未来允许直接 Init 需先定义并测试它的调用合同，不能把裸 Init 设想当作当前产品已出现故障。

跨轮 read 只在 valid 且年龄和字段业务语义满足要求时用于控制。EVB 的远程授权过期或无效时照原业务降级，本地输入仍走原逻辑。通信层不决定关灯或驱动输出。

### 3.4 TX：一次本地快照后再打包

~~~text
到期 / 产品事件
   -> 按报文的唯一 owner 取完整输入（具名源/必要RTE）
   -> 验证 ready、明确业务质量/合法不可用码、单位、枚举、范围及保留字段
   -> 局部 codec struct -> pack 到一份 can_frame_t
   -> DbcComm -> CanIf
         INVALID ──> 本次不提交，统计或报告
         BUSY / OFFLINE ──> 保留现周期重试逻辑
         ACCEPTED ──> 软件受理；不是总线成功
~~~

周期最新值允许原有 latest 合并；主动事件不得替换为下一事件。现 `DbcComm_SendByIndex` 对 BUSY/OFFLINE 等未受理直接返回 false，无默认事件等待/重试队列；迁移保留此合同。忙时周期重试重新取得当前值，若未来产品另批准事件重试，须保存同一次事件及有界生命周期，不用周期合并机制。未 ready 且没有合法协议替代编码才拒提交，TL 电压明确 0xFFFF 不可用码仍按现有协议发送。raw 调试目录若必须保留，可保存最近打包结果并明确只读语义；不能把它用作后续未绑定值的隐式来源。C3 尚未提供通用真实 TX 完成合同，任何 rolling counter/checksum 是否在业务更新、软件受理、实际完成推进必须按协议选择；无该能力则不伪造确认。诊断不被此改造跨层重放。

### 3.5 R1 生成期 compact TX（已实现／软件验收）

用户选择仅优化生成绑定、保持既有发送策略。资格在生成期决定，不增加运行期通用API、抽象或缓存：

~~~text
opt-in false/省略 → 旧生成路径
opt-in true + typed model
  -> 每个TX的完整映射及唯一性
  -> 同一种raw整型C类型、exact int 或非空恒等枚举
        ├─ 满足：完整局部snapshot，无需读old raw
        │         恒等enum校验索引后直接转换，保留codec校验
        └─ 不满足：旧copy raw/转换/查表，保留未映射字段
prepare/pack成功 → 发布最近打包raw → 原DbcComm提交
失败 → 原raw不更新、不submit；已打包但submit失败仍更新raw
~~~

仅TL bindings.json启用compact_tx。0x182的7个uint8字段（3恒等enum）及0x183的2个uint16满足资格；partial、混合宽/符号、physical scaled、置换enum保持旧路径，明确非法配置拒绝。现有9业务值与valid标志、raw全局和兼容接口不删除；三份用户生成注释的调用关系/Doxygen经改写迁入模板，原件逐字备份，默认false仍字节一致，原厂cantools主体不改。0x183实际APP映射ADC无效/>5000→FFFF，但直接raw16写5001..65534仍按旧行为编码，R1不加ready或业务策略门禁。R1实际合入、Host43/43、DBC41/41、两目标0/0及TL ROM减少64B、静态RAM不变，详见[验收](../../07-评审与验证/通信验收/R1-生成绑定优化验收.md)；未板验，R2及后续仍待单独评审。

## 4. 配置工具：从现 Plan 扩展，而不是再发明一套

### 4.1 四类输入，加人工行为边界

| 来源 | 负责什么 | 禁止从它推导什么 |
|---|---|---|
| DBC | node/receiver、ID/IDE、DLC、信号布局、字节序、比例、范围/枚举、可靠存在的周期属性 | CAN 通道物理归属、baud、PinMux、收发器型号、硬件邮箱、业务默认/安全策略 |
| 通信产品配置（现 project JSON + bindings/model） | 网络→物理 channel、节点、方向/周期/超时覆盖、诊断/NM保留端点、映射/owner、明示初值与 invalid/常量、过滤需求 | 实际外设能力、硬件初始化、协议回调行为 |
| 板级配置与能力 | 此 MCU/板可用控制器、PinMux、baud/时钟来源、MB/FIFO资源预算、收发器、唤醒及所需能力 | 由 DBC 自动重分配所有邮箱、修改 SDK 或把一个候选自动写成硬件配置 |
| Kconfig（已解析） | 编译选择 CANx、DBC/ISO-TP/UDS/NM/Shell、受控容量、构建源 | DBC 信号类型/ID、同一事实的第二份用户配置；生成器不得改 .config |
| 手写 C（行为，不是另一个配置数据库） | 设备采样、产品业务/保护、回调、诊断服务与状态机、非模板硬件初始化 | 重复声明可由唯一 Plan 派生的同一报文身份、RTE映射和路由 |

现有 `Plan` 可逐步丰富为主机 GenerationPlan，不新增可编辑中间文件，也不强制重命名。Canonical key 用 (channel, IDE, ID, RTR/data policy)，DBC 是 data frame；同数字标准/扩展是不同线身份，但当前 `project.py:154–166` 按纯ID拒重；`dbc_rx.c:52–54` 已确认精确匹配 ID+IDE，然而 TX static descriptor (`dbc_comm.h:48–54`) 仅含ID/period/tryPack，`dbc_tx.c:45` 核ID/上限而 generated tryPack 填IDE/RTR/DLC；全链路生成命名、TX、route与业务合同未验前保留工具更强限制，不直接放开同数值不同IDE。诊断/NM等保留范围由产品明确，不能只检测列表中的标准ID而忽略 mask/重叠。现系统仅 Classic CAN，DLC 1..8/无复用仍保留，任何扩大范围另评审。

~~~text
读/校验四类输入 -> normalize Plan（确定字段、端口、身份、owner）
    -> 校验方向/资源/路由冲突、诊断优先级、绑定完整及数据模型
    -> 唯一排序/渲染全套文件到隔离目录 -> 生成物清单/hash/diff
    -> golden/check/构建门禁通过后发布，异常则保留旧完整集合
~~~

保留现有 cantools 作为 codec；无需自行实现打包器。已有 JSON schema 可逐步加字段，避免第一步强行加新的配置格式、配置文件层级或引入 ARXML。

### 4.2 每份输出的确切职责

| 输出 | 能否直接由 DBC 产生 | 需要的补充 |
|---|---|---|
| `dbc_generated_canN.h/.c` | 是，已有 cantools | 选网络/端口的命名作用域，固定工具版本 |
| `dbc_binding_canN.h/.c` + `dbc_bindings.h/.c` | 报文静态身份、codec 映射；调度表 | 节点方向、周期超时策略、owner、具名回调 |
| `generated/rte/app_signals.*`、`rte_types.h`、`rte_internal.h`、`rte_comm.*` | 只可推导 network field | 业务字段的类型/单位/owner/有效策略与需要的发布组 |
| `comm_signals.*`（按需调试目录） | 可派生字段路径、标识 | 哪些已启用、来源、读写权、保留范围，不能让 Shell 成为未知写者 |
| `canif_cfg` 数据片段、required mask、RX route | 可派生活动 RX 身份、ID/IDE/DLC/协议 | 通道资源、诊断/NM保留、callback/fence/顺序。先生成与当前通配配置同语义，精确路由另验 |
| `can_cfg` filter 需求和候选表 | 可派生需要接收的键(mask/精确ID、IDE) | 板级 MB/FIFO 资源/合法 filter 宽度、控制器能力与配置；候选先报告，不自动写入原厂或生造初始化 |
| Makefile/生成清单（已有入口） | 可派生已产出的自有源文件 | Kconfig/构建工具既有选择；不生成原厂文件；Keil与Host需同固定输入 |

EVB 当前 DBC route 是通配 data frame 加两个诊断精确 route，且同一通道有一个 DBC fence。首版生成 route 不扩大硬件资源、不改变回调顺序和 fence 语义。下一步按明确需要比较 exact key 过滤/软件 route 资源；如果硬件过滤槽不足，选择已有可证明的通配+软件过滤或报告冲突，不能默认丢 RX。产品 mask 从同一个生成端口表派生，Kconfig 与板级能力不一致立即报错。 若以后批准硬件候选落地，filter 初始化须在 CanIf 安装 ISR RX 回调之前完成；现 Driver 在 CanIf 拥有 RX 后拒绝公开 filt/FLUSH_RX/recv 访问，不能运行期绕过所有权改邮箱。硬件掩码匹配不能替代软件按通道、ID、IDE、RTR及DLC的协议校验。

### 4.3 失败原子性、可重复生成

现 `generate(check=True)` 已不会写/删。R0 冻结Git基线DBC测试36/36，另独立比较36件生成文件（EVB20、TL16）与冻结Git逐字一致；R0时 live 的三份生成物手工注释曾形成严格字节差异，单独记录，不降低断言或覆盖用户注释；R1已经按批准范围将注释改写迁模板，且合入后TL/EVB同一严格check通过；原手工注释已逐字备份。在后续修改前：

1. 将必要的用户 hand-written generated Doxygen 与调用图迁回模板或业务源，生成物内不持续维护手工差异，不以清空注释换通过。
2. 所有输出先 render 完，独立目录检查 UTF-8/路径重定向、源码归属、清单及编译正确性。只触碰工具明确拥有的生成文件；非生成文件一律保留。
3. 比较同一输入生成两次字节一致，--check 只读且给出确切变化；旧生成文件仅在完整新集合通过后删，生成异常不留下混合集合。
4. 最小实现候选：发布批次清单、隔离 staging 及旧集合可恢复备份；每步注入写/删/替换失败，恢复旧完整集合。若 OS 崩溃无法提供跨多文件原子保证，构建入口必须拒绝未完成清单/不一致哈希，避免谎称“全原子”。不使用另一个数据库或运行时解析器。
5. 输入输出目录严格分层，输出只含可再生成材料；固件构建不从人工编辑过的散落临时目录挑文件。软件验证后仍不代表板级 filter 已实测。

## 5. 增量路线：每次只引入必要的变化

编号为本稿建议，正式采用后映射到已有 E/F/G、13–17 阶段，不另立平行主线。每次按明确缺陷→基线复现→最小改动→双独审→Host/目标→需要时独立实板→文档更新的顺序；关闭一个子项不自动代签其他层。

| 子项 | 内容与预计改动点 | 首轮退出标准 |
|---|---|---|
| R0 冻结现状 | `tools/can_dbc_tools/tests`、真实两产品配置/生成物、现 DbcComm/APP/Shell 读者 | 冻结提交基线36/36严格DBC重跑，live单列三份注释差异；9 TL字段owner；EVB 21已绑有写者、19已绑无写者、15未绑TX字段，RX另2字段使用或ignore/算法边界及CmdCounter已绑无reader；golden bytes、MAP/sizeof；严格check无写 |
| R1 TurnLamp（先两个TX） | 用户已选仅优化生成绑定及相关模板；保留 `lamp_signals.c` 与 DbcComm/APP 的现行行为，不改异常策略 | 两报文9字段来源明确，R0九场景、golden字节、当前接受/拒绝、BUSY/OFFLINE/禁发/重启均与现版一致；raw读者语义明确、不强删；R1实际软件/目标与合入已验，参07；实际执行时间、栈和板测未验 |
| R2 EVB 一组 RX | EvbActuatorCmd 的生成模板与 APP具名 group read（如收益明确） | 正常完整九线字段校验后七业务量一次发布；错DLC/身份/超龄拒收不续时，合法 Load0 INVALID+Load1 ON 在有授权时只降级0路且仍更新整组接收证据；边界、disable/门面reinit、跨零、fence，S2本地路径正常 |
| R3 EVB TX owner 闭合 | 19已绑无写者、3周期未绑字段及3事件12未绑字段先分类确认owner/有效策略，不自动新增实现（每个独立审批/最小分组） | 每活动字段有来源，缺失/重复拒；从未触发事件发送0次，事件完整载荷才允许一次请求，错误/忙/离线不伪确认，计数规则待协议；不先扩大事件功能 |
| R4 生成 Plan 扩展 | 现 `project.py`、`generator.py`、`mapping.py`/`rte.py` 及模板 | 明确四输入，验证每种冲突；先生成同语义 CanIf 静态片段、真实编入；诊断保留，通道 [3,0]/方向/IDE/RTR/DLC等反例、硬件能力不足报告，不动SDK |
| R5 过滤与生成批次门禁 | capability + filter候选、整批生成脚本；Host Product B | 同一份DBC更新 codec/binding/RTE/route/filter候选；中途失败整套旧输出不破坏或构建拒不一致；严格check只读、稳定再生与真实构建。获批硬件filter只在CanIf接管RX之前配置，软件身份和长度校验保留；仅批准的板配置进行观察 |
| R6 两产品收口 | 双目标原生构建、同配置资源和实板/模拟条件 | TL普通周期 TX 对照与 EVB局部RX/APP行为，黄金字节、实际采样/时序分列；无实物第二产品仅模拟，不宣称量产/实车；实际预算不合则回退无收益改动 |

### 5.1 验收矩阵（设计门槛，尚未执行）

| 维度 | 输入/故障 | 明确观察 |
|---|---|---|
| 位布局 | Intel/Motorola、signed、scale/offset、enum洞、越界、DLC 0/9、IDE与同值ID | 同基线黄金字节，非法配置/帧不受理，无符号/有符号不误窄化 |
| 数据所有权 | 缺owner/重复owner、错方向、多个声明同写者、明确保留常量、未启用事件 | 工具报确切字段及来源；不存在默认成功或非法发送入口 |
| RX组 | 正常/末字段非法、合法协议invalid、时间戳0/回卷、age=T-1/T/T+1、disabled/门面reinit/fence | 九线级检查、七业务一次发布；拒收不续期、不半发布；合法invalid刷新接收事实且对应单路APP降级，不误使其他路失效 |
| TX周期 | 首发/100ms与50ms相位、迟到多周期、snapshot非法、Busy/Offline、禁发重启 | 原 pending/latest/重试符合当前行为；未ready且无合法替代编码才拒提交，协议明确的不可用码仍可发送；入队与线上完成不同 |
| TX事件 | 未发生、两次相继事件、满队、硬错、恢复 | 不使用旧值替代下一事件，不盲重放；失败/重试边界由产品定义 |
| 配置路由 | [3,0]非连续端口、重ID、mask重叠、诊断ID/IDE/RTR数据、错误节点与订阅方向、Kconfig禁用端口、板邮箱不足 | 生成前报错/冲突或明确合法选择；不因无能力而静默漏收，不以真实诊断路由走DBC |
| 事务 | render/写第N个文件/stale删除/替换失败、非生成/重定向目标、重复生成、--check | 旧完整输出恢复，或清单阻止混合构建；check前后所有文件SHA/数量不变 |
| 资源 | 固定产品、配置、选项，原生EVB/TL同源构建 | Code+RO、RW+ZI、关键RTE/codec/队列 sizeof、栈和ISR/前台预算分别；若无节省不做无谓去缓存 |
| 实板 | 仅批准的独立EVB、实际两CAN通道，已核资材和恢复 | Host/编译不代签板验；无第三/第四路连接或第二实物产品保留待验。避免在存在存储风险的普通EVB镜像进行未获批准的写擦 |

## 6. 资源与文档更新边界

R0 已核实际 MAP 与目标布局：[验收篇](../../07-评审与验证/通信验收/R0-DbcComm-RTE现状验收.md)记录 TL store20B+now4B、raw全局11B，EVB store656B+now4B。当前TL的9 bool、9 typed 值及两个raw结构体不等于可全部删除，仍需确认全部消费者及后续生成器改动的实际收益。不因为消除软件副本反而增加多个运行期转换、额外队列或每路通用服务对象。实际 CPU/栈/ISR 证据以后按同输入测，不先报节省数字。

正式设计更新建议落在 `docs/03-框架设计/通信层` 与配置工具主题，同时 `02-系统设计` 已确认稿只在用户批准演进时同步；`07-评审与验证` 单独保存真实复现和验收。R0 实证已在[07 验收篇](../../07-评审与验证/通信验收/R0-DbcComm-RTE现状验收.md)记录，技术证据与正式文档已双审，R1仅优化生成绑定且保持现策略已完成软件验收及实际合入，见对应验收篇；R2～R6进入实施前逐项评审，不预置新增实现 PASS。任何正式实现均需列出生产、生成模板、测试、配置、文档修改文件；源和输出统一按 coding.md，SDK/reg 原厂只读。

## 附录 A：实际源码对照（只读，不宣称外部项目已在UFM验证）

| 参考项目 | 可借鉴的真实代码 | 不移植的部分 |
|---|---|---|
| HaloOS | `vcos_studio/configurator/basic_func_module/autosar_utils/autosar_utils.py:5095–5142` 的直接RTE宏判定；`vcos_studio/configurator/func_module/generator/rte/context/functions.py:954–977` 当满足条件才不建存储；`vcos_studio/configurator/func_module/generator/rte/template/Rte_Swc.h.jinja2:204–211` 调 COM；`vcos_studio/configurator/func_module/generator/rte/rte_parser.py:427–452` 根据接收需求派生通知/超时。COM invalid/timeout处理按状态区分。 | 同核/同OSA、raw=physical、无更新/超时等严格条件不可泛化。保留UFM设备直接调用；不搬ARXML、OS/SchM、多核分区、全套PduR/RTE/COM shadow。 |
| ZephyrECU-main | `components/can_comm/src/can_comm.c:49–113` 核DLC/ID/IDE及整组raw范围，再提交完整PDU状态；`can_scheduler.c:18–84` 到期、触发、min_delay、BUSY和真实完成分开；`app/src/app_tasks.c:17–90` latest/valid+APP授权、事件计数。 | 同时缓存int64 raw及PDU payload、mutex/回调数组、scheduler+dispatcher线程各2048B；它的RX timestamp取dispatcher k_uptime_get，不替换UFM ISR时标。无独立业务RTE模型，不照搬raw耦合。 |
| as-master | `infras/communication/Com/Com.c:599–659,767–824` 完整PDU→计时通知、超时替换/保持；:524–549 group shadow事务；Gauge的typed配置/20ms周期见示例。 | Gauge读COM不检查返回；不搬PduR、复杂I-PDU、全类型shadow。 |
| XMen | `BSWCode/Com/src/Com_RxInternal.c:916–949,961–991,1159–1225,2671–2703,3059–3105` 活动长度门控、前台处理、group shadow、invalid/timeout；`Com_TxInternal.c:1104–1175` 组提交后TX；`BSWCode/CanIf/src/CanIf.c:1729–1775,2368–2433` controller/HRH/type/长度匹配。 | 只取事务及验证边界，不上OS/SchM、PduR、常驻组影子；此仓未找到真实DBC/ARXML/RTE生成器、SWC示例或生成件，不虚称参考其生成链。 |

## 附录 B：配置工具对照（参考相对各项目根路径）

- HaloOS：`vcos_studio/configurator/func_module/import_file/dbc_importer.py:63–93,131–172`（先校验节点）；`vcos_studio/configurator/cmd_adaptor/func_logic_layer/import_func/import_dbc_and_ldf_handler.py:121–136` 同一导入触发 COM 与 mapping；`vcos_studio/configurator/func_module/module_management/arxml_handler/system/initial_arxmls_manager.py:30,97–124` 公共网络配置与厂商MCAL分开；`vcos_components_communication/net_dev/canif/config_plug_in/update_initial/initial_canif_ecuc_parser.py:78–219,230–290` ID/DLC/IDE路由和厂商提供的HOH匹配。借数据来源区分，不借OEM默认sender/初值0或ARXML层。
- ZephyrECU-main：`tools/dbc_codegen.py:93–150,153–234` DBC+覆盖节点/方向、RX超时、ID+IDE、长度、范围、碰撞检查；:420–445 check严格但逐文件写，不是整批事务。:197–207 拒raw_invalid或缺初值clamp0不可照搬。生成 `can_cfg.c/h` PDU表、`can_signals.c/h` typed raw；CanIf实际每唯一ID+IDE安装精确filter（chosen单控制器），不能把其结果当成多路或MCAL通用配置。
- as-master：`tools/generator/Com.py:827–912` 从DBC+me+network派生COM；`CanIf.py:198–267` 派生HRH/HTH及收发；`PduR.py:315–362` from/to路由。借多层同源派生；不能复制 CanIf.py:257/262 首越界HOH校验、Com.py:678–684 小端group末位错误、:882–884数组RTE TODO、非本机一律RX未检查receiver。独立诊断/NM配置示例 `app/app/config/Com/{Com,CanIf,PduR}.json`。
- XMen 的帧路由与COM组合同可用于独立Host负例；没有可用生成器证据，不能以其作为工具实现基线。

## 附录 C：本稿实读 UFM 重点（本轮R0已冻结；版本及差异见验收篇）

- `project/turn_lamp/config/{turn_lamp.json,bindings.json,signals.json,turn_lamp.dbc}`；`lamp_signals.c`、`generated/{dbc_binding_can0.c,rte_comm.c,rte/app_signals.c,rte/rte_internal.h}`。
- `src/tasks/cvm0146_evb/config/`（CAN0/1 DBC、product/bindings/signals）；`generated/dbc_binding_can0.c`、`dbc_binding_can1.c`、`rte_comm.c`；`canif_cfg.c:28–84`、`evb_load_requests.c:5–75`。
- `src/mid/dbc/{dbc_comm.c,dbc_rx.c,dbc_tx.c,dbc_comm.h}`。
- `tools/can_dbc_tools/can_dbc/{project.py,generator.py,rte.py,mapping.py}` 和模板；现有 `tests/test_tool.py`、`test_dbc_comm.py`、`test_product_b.py`、`test_matrix_swap.py` 作为首轮扩充基础。
