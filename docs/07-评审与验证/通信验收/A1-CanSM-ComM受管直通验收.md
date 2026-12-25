# A1：CanSM / ComM 受管直通专项验收

> **公开候选边界：** 下文为已记录的对应冻结候选历史证据；公开分单元候选不包含用户私有 GPIO 声明和独立共享通信矩阵变更。A1 洁净分单元链实际 Host 42/42 通过；managed 目标的最终独立构建见[S0–S2 洁净公开候选复验](../平台收缩验收/S0-S2-CVM0146单平台验收.md#7-洁净公开候选复验)；历史实板结果仅用于对应实测镜像，不自动成为新候选或全部产品的板测结论。原始设备日志、抓包和私有证据不随仓库发布。

**2026-12-25 · Host / 目标构建证据**。范围是 A0 受管基础上的 ComM/CanSM 前台协作、生命周期事务及 EVB Body Demo 无 NM 直通。设计见 [CanSM / ComM 受管直通](../../03-框架设计/通信层/CanSM-ComM受管直通设计.md)，A0 已验边界见 [CanIf 受管通道专项](A0-CanIf受管通道验收.md)。A1 不完成真实 EVB 首次启动、控制器/收发器实际停止、实际旧邮箱隔离、唤醒或网络协议；CAN 真实硬件仍采用原默认产品路径，managed 预设本轮仅用于独立软件和目标编译。

## 1. 版本与独立复核

G2 V3 设计基线 SHA-256 `3a2b3a50131ddd698a917ba48b0664e2133b98cb096e4fa735a2836ba784015e`。功能与规范/轻量性两次独立审查对最终源进行复签。本次代表性最终输入指纹（全量 Host 27 项记录见 §2）：

| 文件 | SHA-256 |
|---|---|
| src/mid/can_sm/can_sm.c | `d1e5303e1f6255c9262a68c59a57ba906b12bc93df6ef5c5bbccb464e1209f59` |
| src/mid/com_m/com_m.c | `2e02874d484c2fd244d74ff47efd4a7fb854576298dbaac64398c700e253cb3b` |
| src/include/ulp/can_sm.h | `d9eba63ac457520deacc046eade66c2103e529f21c5394b8081284e2a587383c` |
| src/include/ulp/com_m.h | `dcccd0023968edfc4fbb09b793f0a8dc374004b69b34f9f8cc6f38671df194b1` |
| src/boards/cvm0146_evb/board_cfg.c | `2c183f0ca498d0a98263442cf94d49c1f978d2b4e6facf1ed0599b9a32bca8f2` |
| project/evb_body_demo/body_app.c | `1a70fe63dba60dc52bf670ed74b32b2b5b31f63e87137b8713ec6de8c1062236` |
| project/evb_body_demo/tests/test_managed.c | `908937ceb833af2a745612f878d41dca42033598483de2c29e48ebb60c276899` |
| project/evb_body_demo/tests/run_host.py | `16885cceb849cec683151710d754f41baa016a0ffcb937d80231025bda15c631` |

初版复现静态受管数量校验缺陷及 native ABI 下延迟产品 policy-invalid 被误改质量的问题，最小修正分别明确完整身份集合校验、在同一轮安全收尾保留真实策略质量。STOPPING 时旧 status 故障不应代替唯一板级 POLL，故最终实现明确只消费旧状态事件并补 committed-status 用例；该新增用例只有修正后测试记录，未造修正前 red。审查另覆盖启动凭证、短代际失效、PREPARE/ABORT/COMMIT/POLL 及 STOP_PENDING→STOPPING 边界，未把 fake 结果当作物理证明。142 个 SDK/reg 文件与前序基线一致。

## 2. Host 结果

真实 CanSM / ComM / CanIf / CanBuf / DbcComm / 生成 RTE / main / body_app / board_io / comm / demo_signals 全部参与受管 Host；驱动/I/O 和板级角色替代，wrap 仅观察最终输出、上报、事件次数并在指定真实前台位置注入请求变化。GCC strict C99、`-Wall -Wextra -Werror`，native 与 short-enum 独立进程。21 个场景分别执行两种 ABI，42/42，逐项执行轨迹一致，27 项 Host 输入指纹验证未发生变动。

| 范围 | 独立场景 |
|---|---|
| 配置/仲裁/冷启 | identity（身份及集合）、owners（多用户）、cold、enable、open-race（enable→open 代际）、passive |
| 产品同轮交接 | late-release、late-disallow、late-policy（健康报文的真实策略质量）、local、generation、late-event、zero-gap |
| 停机和撤销状态 | stop-overflow、abort、abort-fail、commit-rx、commit-wake、prepare-rx、committed、committed-status |

保留的完整执行记录位于本地 本地隔离验收证据（未公开），SHA-256 `37abd523ad5c050c98e46f3f47ac53d52fb0c84cc5952285247d58b6590bf8a6`。以上场景证明软件与假板合同，不证明外部实际物理状态。

| 回归 | 实际结果 |
|---|---|
| 原 Demo 行为 | 52/52（26 × 2 ABI） |
| Demo wire | 9 帧、11 黄金向量、22 错误 DLC、8 错误 raw range 通过；trace SHA-256 `27941d95dce9ef407d3b7e307eab23c61a1044143847968e7088d09be4c07a5e`，与 A0 一致。 |
| A0 CanIf | 48 个 managed 场景执行及 2 个 opt-in legacy 均通过 |
| scripts/tests | 43/43 |
| 全量 DBC | 36/42；与 A0 冻结对照中确认的 2 failure + 4 error 一致，未新增失败。 |

未通过项目继续保留 A0 验收中的证据：`test_distinct_dbc_and_node`、`test_index_tables_with_sparse_one_way_channels`、`test_invalid_project` 均为 buses[1] IndexError；`test_runtime` 缺少 dbc_can1 / can1_bench_request_valid_count；`test_session_editing` dirty False；`test_stability_and_guard` 7 != 11。单路现行配置与旧两路测试 fixture 的缺口留待配置工具工作，不宣称全量 DBC PASS。

## 3. 目标编译与资源

A1 managed Demo 独立预设真实目标构建 86/86，0 error/0 warning。MAP 资源单位为字节，比较与 A0 保持同一真实基线：

| 项目 | 默认 Demo | A0 开关开启（仍 legacy 产品入口） | A1 managed Demo | 相对默认增量 | 相对 A0 开关开启增量 |
|---|---:|---:|---:|---:|---:|
| Code | 121856 | 123112 | 128804 | +6948 | +5692 |
| RO | 3508 | 3508 | 3556 | +48 | +48 |
| RW | 1080 | 1168 | 1168 | +88 | 0 |
| ZI | 10524 | 10524 | 10544 | +20 | +20 |

A1 managed HEX SHA-256 `822e44196e910fc65582b12de1b1f41fb1c09583a67224bf535701349cabe3fd`；MAP SHA-256 `2a6f8f97077185586cfa10b272693ad2c15f968fcf71e8fdb154af94d76c0441`。真实 preset 链接全部九个 CanIf 受管入口、四个 CanSM API + 三个角色、ComM init/get；ComM request/allow 已编译但因真实板级/APP 未接请求刺激而被裁剪。额外诊断链接强制留存 request/allow，Code 增加 180 B（128984 B），MAP SHA-256 `f816e5b0413142dd0e05e23e8f8ff3b7abe9a62852ac145f0cf5375e72324e1b`，不把诊断链接计作实际固件或完整 A2/产品配置开销。

Code 的主要实现/变化清单（相对已开启 A0）：

| 模块 | 字节 |
|---|---:|
| CanSM，新链接 | 3402 |
| ComM，新链接 | 514 |
| CanIf | +1622 |
| CanBuf RX | +42 |
| Demo comm | +442 |
| Demo body_app | +496 |
| EVB board | -630 |
| Demo main | +28 |

板级减少包含链接选择差异，不是优化了原厂执行路径。其中余量/库/对齐等变化以实际 MAP 总量为准；未知目标运行栈、循环 CPU 负载及 ISR 延迟留待实板，不以编译资源代替测量。

三套默认预设均重新真实构建，0 error/0 warning，HEX 与已验 A0 关闭预设逐字节相等，Code/RO/RW/ZI 总量无变化：

| 预设 | 编译源 | Code/RO/RW/ZI（B） | HEX SHA-256 |
|---|---:|---|---|
| CVM0146 EVB | 118/118 | 225668 / 13552 / 2624 / 23116 | `6840604a06ea4196e12432f1e6b5dd3e01b17c0986d71f08960acc112002f7a9` |
| TurnLamp | 81/81 | 89472 / 2552 / 480 / 9548 | `edc64977f942e48567cb188658b441711acd7c42e473b63c60091baf8e8c4ee5` |
| EVB Body Demo | 84/84 | 121856 / 3508 / 1080 / 10524 | `bae932c19d401644b249cf5a0c4dc0d5e73d89a4495722466083b0bad82ad678` |

上述三默认结果及独立 managed 构建详细对照位于本地 本地隔离验收证据（未公开） 和 `candidate-final-reports/`。构建不污染默认 build 产物或产品工程配置。

## 4. 验收结论与尚未证明事项

A1 软件专项可以完成交接：实际两 ABI、完整前台假板输入、最终真实目标构建均有独立证据，已有六个 DBC fixture 失败仍开放。当前受管 EVB 预设没有实际网络或电源请求源、板级 START 返回 UNPROVEN，真实开启不承诺成功；实际 stop role PREPARE 返回无副作用 UNSUPPORTED。没有烧录 A1、没有用 J-Link/Kvaser/串口 验证物理唤醒或实际停机。

A2 首先需要独立可信的 cold / old-isolation 证据、真实控制器 status/时钟安全边界、callback/MB 责任及故障恢复；不能将 false 请求、软件 CLOSED/NO、状态返回值或没有 ACK 当作物理停止。B 以及后续 CanNm/UDS/Power/Wakeup 的产品与协议边界另行设计验证；暂不改变 SDK/reg。
