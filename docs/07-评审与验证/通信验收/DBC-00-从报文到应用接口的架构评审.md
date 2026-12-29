# DBC-00 从报文到应用接口的架构评审

2026-12-29 · 只读自评。工作树基点 206daa9，包含已有 CAN-14 等未提交改动。以 Body Demo 为主线，交叉核对 CVM0146 EVB 和 TurnLamp。本文补充[增量设计](../../03-框架设计/通信层/DbcComm-RTE设计.md)和 [R0 现状验收](R0-DbcComm-RTE现状验收.md)，沿用已有 R1～R6 的验收范围。以下组接口均为建议。

## 1. 决策摘要

保留单前台、整帧校验、按报文计时和静态生成。先在一条接收命令上增加具名组读取，让应用一次获得业务字段和状态。发送方向先明确已绑定字段与未绑定字段的写入者。保持现有单信号接口、周期调度和事件发送行为，待对照用例稳定后再逐项精简。

## 2. 走查一条命令

CAN0 收到 0x120 LampCommand，DLC 6，超时 200 ms。路径相对 project/evb_body_demo，公共模块从仓库根目录起算。

| 步骤 | 实现位置 | 谁写什么，何时生效 |
|---|---|---|
| 1. 接收交接 | src/mid/canif/canif.c 的 receive、dispatch | ISR 交付帧和接收时刻。前台弹出后按接收边界及精确路由分发。回调只在调用期间使用该帧 |
| 2. 计算年龄 | comm.c 的 comm_rx_run、comm_dbc_receive | 先处理链路与超时，再分发。用当前前台时刻减入队时刻。取时后才到达的新帧按年龄 0 处理 |
| 3. 校验和提交 | src/mid/dbc/dbc_rx.c 第 41～76 行，generated/dbc_binding_can0.c 第 24～49 行 | DbcComm 校验身份、帧类型和年龄。生成绑定在临时 raw 中完成 DLC、解包和范围检查，成功后提交最近原始值。失败不续时 |
| 4. 发布 | generated/rte_comm.c 第 8～30 行 | 生成适配器把枚举和数值写入 rte_store，最后更新共享的 generation、updated_ms、valid。超时只清有效位，旧值可能仍在 |
| 5. 使用 | body_app.c 第 141～179、220～251 行 | 灯光和 RGB 分别读六个字段。应用判断授权、是否已收到授权后的新命令、闪烁时间关系和各路 INVALID，再决定是否使用 |
| 6. 输出 | main.c 的 body_demo_run、board_io.c | 前台重新核对通道权限后执行输出。命令、应用请求、驱动应用结果和引脚读回分别表达 |

**边界例子**　接收时刻为 1000 ms，1199 ms 分发时仍有 1 ms 有效期。1200 ms 才首次分发则直接拒收。失效后单信号读取仍可能写出上次的值，调用者必须同时看有效性。新鲜命令也可能缺少远程授权。某路收到合法的 INVALID 枚举还需该路业务降级，不能让它替代整帧合法性判断。

## 3. 走查一条状态和一条事件

| 路径 | 写入与交接 | 成功含义 |
|---|---|---|
| 0x180 LampState，50 ms | demo_signals.c 的 demo_publish 读取业务状态和 IO 结果，写 RTE。generated/dbc_binding_can0.c 第 53～77 行从原始结构取快照，rte_prepare_can0_lamp_state 覆盖已映射字段，编码成功回写快照 | 快照表示最近成功编码的内容。后续 CanIf 仍可拒收。入队也不能证明硬件发送完成 |
| 0x181 ButtonEvent，手动 | body_app.c 第 406 行按按键边沿调用 demo_event。四个写接口都成功后才调用 comm_event_send。失败增加拒绝计数 | 当前边沿只有一次提交机会。中途失败不会提交半帧，但先前成功的字段可能已经改变，不能假定 RTE 回滚 |
| 周期重试 | src/mid/dbc/dbc_tx.c 第 25～51、127～139 行 | BUSY 等 10 ms，OFFLINE 等 50 ms。重试重新取当前值打包。事件不能套用周期帧的最新值替换策略 |

## 4. 数据所有权和保留条件

| 数据 | 唯一职责 | 精简边界 |
|---|---|---|
| 帧字节、时间戳、队列位置 | CanIf 管 ISR 到前台的交接及轮次边界 | 保留复制和同步。不能把临时帧指针交给应用长期使用 |
| 编解码与 raw | codec 只做线格式运算，生成绑定管理最近成功解码或编码的原始值 | 保留临时解包对象。永久 raw 镜像要按报文查外部读者、未绑定字段、诊断和测试，再决定是否删除 |
| hasValid、elapsedMs、isTimeout、pending、retryMs | DbcComm 管报文时效与发送计划 | 不在 RTE 或 APP 引入第二套接收超时计时器 |
| 业务值与共享状态 | 生成适配器发布 RX，应用通过写接口提供 TX。RTE 存放值与对外状态 | 组读取只复制调用者需要的快照，复用现有存储。不要再建常驻组缓存 |
| lamp_seen、rgb_seen、permit_gap | 产品通信适配器记录历史及同一轮内的授权中断 | generation 回绕可为 0，不能用非零替代“曾经收到”。同轮 DENY 后 ALLOW 也不能丢掉中断事实 |
| 模式、授权基线、输出策略 | APP 决定何时采纳请求，板级提供应用结果及反馈 | 保留本地优先和单路降级，不把产品规则放进 codec 或 RTE |

## 5. 偏差、风险与处理顺序

### 5.1 优先明确发送接口的写入权

tools/can_dbc_tools/can_dbc/templates/dbc_binding.h.j2 第 51 行统一提示填写 raw 后调用 send。对应 dbc_binding.c.j2 与实际生成的 LampState 会从 RTE 覆盖已映射字段。直接写 raw 的调用方可能收到成功返回，却发出另一组值。先按完全绑定、部分绑定、无绑定生成准确的所有权说明，配合逐字段黄金字节验证。保留未映射字段来源和已有外部读者。

### 5.2 优先验证周期写入失败

demo_signals.c 第 33～87 行有 47 处周期状态写入忽略返回值。generated/rte/app_signals.c 中部分枚举写入越界时会返回 false 并保留旧值。若本轮其他字段已更新，打包可能组合新旧值。此次确认了代码路径，未复现正常产品输入会触发越界。先注入一次中间字段失败，检查写入状态、最终字节与拒绝统计，再决定整组拒绝、保持上次完整值或协议无效编码。不得擅自替产品选择默认值。

### 5.3 先试一组 RX，保持现有单信号入口

body_app.c 的 read_commands 对灯光和 RGB 共调用 12 次，只从各组第一个字段取状态。当前前台没有在这些调用之间发布新帧，未发现跨帧拼接。维护风险来自代码默认六个字段永远同源。建议生成 app_signal_read_lamp_cmd(&cmd, &status)，以业务组名为接口名，传出红绿蓝请求、周期、点亮时间和标签。返回值表示整组当前有效，状态保留该报文的更新时间和代次。参数错误不写输出。超时后禁止据旧值执行动作。

生成期核对同通道、同报文、同状态来源。不能把 CAN1 的授权和 CAN0 命令合成一份“同时更新”的快照。不同来源的组合仍由应用按独立时间和授权基线处理。单独读取授权等少数字段仍可使用单信号接口。

### 5.4 明确不同方向的状态含义

generated/rte/app_signals.c 第 120～142 行的 LampState 读回只填 valid，generation 与 updated_ms 为零。此处 valid 表示字段有过成功写入，不能据此判断线上新鲜度或发送结果。RX 则按报文维护完整状态。建议在生成头文件中按方向说明，对需要时间信息的信号再启用完整状态。不要为所有 TX 字段新增时间戳。

### 5.5 保留产品适配边界

Body Demo 的 APP 已通过 app_signal_* 访问业务值，同时调用 comm_enter_remote、comm_take_permit_gap、comm_lamp_seen 和 comm_rgb_seen。它仍依赖产品通信适配层。把新接口限制在业务名、单位、类型、状态，避免 APP 直接包含 can_cfg.h 或原生 DBC 结构。保留现有状态历史与接收边界，暂不增加通用管理器。

## 6. 与已有阶段衔接

- **R1**　TurnLamp 的 lamp_signals.c 已经通过业务接口写入 9 个字段。保留两个 TX 的既有优化，用作黄金字节和部分映射回归基线。
- **R2**　优先按已有设计选 CVM0146 EVB 的 EvbActuatorCmd。src/tasks/cvm0146_evb/evb_load_requests.c 分别读取输出许可、负载请求和闪烁参数，适合验证一个具名组。Body Demo 的 LampCommand 作为第二产品对照，避免接口绑定某个 CAN ID。首轮只做一个组。
- **R3**　周期写入故障注入和字段所有权核对按报文推进。R0 的历史缺失数量不直接当成本轮缺陷统计。
- **R4～R6**　复用 CAN-09～13 已有路由和滤波生成。后续检查组定义、配置一致性及资源差异，不重复建设硬件配置工具。

下一步验收应覆盖正常、错误 DLC、超龄、超时后旧值、拒绝帧不续时、合法 INVALID 单路降级、重新授权等待新帧、关闭与重开、时间回绕。要求既有单信号接口和黄金字节保持一致，比较实际代码段、静态 RAM 和调用栈后再推广。

## 7. 本轮证据

| 层级 | 结果与限制 |
|---|---|
| 主机 | tools/can_dbc_tools/tests 的 test_dbc_comm.py 6 项、test_compact_tx.py 5 项通过。Body Demo 7 个场景按两种枚举宽度运行，14 次通过 |
| 目标 | 本轮未编译，无新资源数据 |
| 实板 | 本轮未烧录，未验证实际总线与执行器反馈 |

复现命令在仓库根目录执行。未修改固件、生成器、项目配置或生成产物。

~~~powershell
$env:PYTHONPATH = "$pwd/tools/can_dbc_tools"
python -B -m unittest discover -s tools/can_dbc_tools/tests -p test_dbc_comm.py
python -B -m unittest discover -s tools/can_dbc_tools/tests -p test_compact_tx.py
python -B project/evb_body_demo/tests/run_host.py --case authority --case timeouts --case event_queue --case event_partial --case remote_fence --case txg0 --case zero_poll
~~~

## 附录　参考依据与取舍

- [AUTOSAR COM R24-11](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_COM.pdf#page=68) 的信号组同步和 [RTE R24-11](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_RTE.pdf#page=586) 的隐式通信与失效处理。借鉴一致读取和状态语义，不声明完整标准兼容。
- openAUTOSAR classic-platform 的 communication/Com/src/Com_Com.c 第 603 行附近使用保护区复制到影子缓冲。AutoAS 的 infras/communication/Com/Com.c 第 538 行附近按组复制。当前前台串行，先验证调用方快照，避免重复常驻缓存。
- OpenBSW 的 libs/bsw/cpp2can/include/can/canframes/CANFrame.h 将 ID、载荷与长度放在帧对象内，作为传输边界参考。cantools 的 database/can/c_source.py 提供打包、解包和范围检查生成。继续把产品许可与超时策略放在这些代码之外。
