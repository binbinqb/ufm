# DBC-08 · 周期状态加发与运行时切档

## 谁需要这条发送路径

Body Demo 的两个报文回答的是不同问题。CAN0 `0x181 ButtonEvent` 表示“刚才发生了哪个按键边沿”；`0x182 ButtonState` 表示“现在三个键、选择模式和发生序号是什么”。前者不能因重试被当成新边沿，后者在总线恢复时也不应把历史状态排队补发。

本期只让 ButtonState 支持两件事：LOCAL 保持 100 ms 心跳，REMOTE 用 50 ms；模式发生变化时，不等下一个周期，额外请求发布最新状态。本地输出、远程授权、按键消抖和模式判定仍由原产品控制。电压帧 `0x281` 不变。EVB 和 TurnLamp 不启用这两项功能。

## 配置和数据所有者

| 位置 | 职责 |
|---|---|
| [can0.dbc](../../../project/evb_body_demo/config/can0.dbc) | 报文 ID、线位、单位和基础周期。本例基础周期 100 ms。 |
| [evb_body_demo.json](../../../project/evb_body_demo/config/evb_body_demo.json) | `messages.ButtonState.request_latest: true` 开启状态加发；`alternate_period_ms: 50` 增加第二档。两项独立选配。备选档必须是 1..65535 的整数且不同于基础周期；0 不是禁用。 |
| [signals.json](../../../project/evb_body_demo/config/signals.json) / [bindings.json](../../../project/evb_body_demo/config/bindings.json) | 一个生产者、一个完整周期 TX 组，同时覆盖该报文的全部线字段。无组、未映射字段、手动事件、接收帧不能选用本策略。 |
| [demo_signals.c](../../../project/evb_body_demo/demo_signals.c) | 把五个值作为一次已校验的前台快照提交。只在已有快照且前后模式不同时请求状态加发；首次上电由现有首周期发送。 |
| [main.c](../../../project/evb_body_demo/main.c) | 完成本次 TX 后选下一个间隔的档位。上层不保存 DbcComm 时间或重试计数。 |

桌面工具的报文表显示“最新状态加发”和备选周期；这两个选配字段在产品 JSON 维护，没有新增控件。已有基础周期仍可在 GUI 编辑。临时改成 0、与备选值相等、或改成 RX/OFF，编辑器仍能改回来，但不允许保存或生成矛盾配置。组预览与实际写盘使用同一个模板。备选周期生成的两个 APP 周期宏不得与现有应用 enum 常量或枚举别名重名，生成前拒绝冲突。

## 从应用到总线

```text
               body_app_step：得出按键、LOCAL/REMOTE 和序号
                                    │
               demo_publish：一次校验并提交完整 ButtonState
                                    │
                  模式有变化？──是──→ request_latest：pending = true
                                    │
         本轮 elapsed → RunTx：到期？──是──→ pending = true
                                    │
                  已到重试时刻？──否──→ 保留 pending，不打包
                                    │ 是
                    读取此刻快照 → 编码 → CanIf latest-only
                           │                  │
                       编码无效              BUSY / OFFLINE
                       清本次请求            等 10 / 50 ms，再取最新

          本轮 TX 结束 → set_period(100 或 50)，为下一段时间选择节拍
```

生成的 `app_signal_write_button_state` 失败时不发布任何成员，旧快照仍在；`app_signal_request_latest_button_state` 返回真仅表示设置了待发标记，不代表入队，更不代表物理 ACK。无已发布快照或 TX 被禁用时直接返回假，不记账。每次成功或失败尝试只使用当时的最新值，不保存事件负载副本。周期到期与一个或多个加发请求落在同一轮时只提交一次；两个不同时刻的前台轮次仍可能分别发出，**这不是最小帧间隔限流**。

| 条件 | 相位 / 待发行为 |
|---|---|
| 正常到期、长时间未调度 | 相位保留余数，每次调用每报文最多提交一帧，不补历史周期。零 elapsed 不推进、不发送。 |
| 已入 CanIf 队列 | 结束这次请求；可替换队列中的同键周期状态。控制器完成/ACK 是另一层证据。 |
| BUSY / OFFLINE | 分别按 10 / 50 ms 退避。新请求不提早绕过退避，到期按最新有效快照重试，不重放旧值。 |
| 打包失败、INVALID | 本次结束；由下次独立到期或新请求再尝试。 |
| 有效换档 | 从已消费的时间边界将相位置 0。已存在的 pending、重试时间不变；每轮重复设相同档位不推迟到期。 |
| 0、第三档或超范围参数 | 拒绝，原相位/周期/重试不变。只能通过既有通道使能 API 关 TX。 |
| 禁用、再启用 | 禁用清待发和退避，不缓存加发；可在禁用期间选档。再启用沿用所选档并按原策略首个正毫秒到期。重新 Init 恢复 JSON 基础档。 |

旧产品未 opt-in 时不生成这两个应用接口，常规即时手动发送和周期心跳不变。不得用 ButtonState 的最新态合并代替 ButtonEvent 的逐边沿发送；中断和多任务不得直接并发调用这些前台接口。

## 维护与验证

`DbcComm_TxMsgType` 复用原来的 `phaseMs/pending/retryMs`，增加两字节的 `periodOverrideMs`（0 表示使用只读描述符）。在当前目标 ABI 上该字段占原填充；不增加第二套调度器、计时器、消息队列或常驻业务快照。不能把槽位大小不变说成整个固件 ROM/RAM 不变，资源结论以对应产品的 MAP 为准。

[本专项验证记录](../../07-评审与验证/通信验收/DBC-08-状态报文调度验证.md) 区分 Host 与实板；[三产品放行标准](../../07-评审与验证/通信验收/DBC-08-三产品回归与生成物放行.md) 规定正式产品与生成物如何核对。
