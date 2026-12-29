# DBC-03：EvbActuatorState 周期发送组

**范围：CVM0146 EVB，CAN0 标准帧 0x180，DLC 8，周期 20 ms。** 本文只描述该试点，不改变 TurnLamp、Body Demo、周期重试调度、CAN Driver 或原厂 SDK/reg。DBC-01 确定职责；DBC-02 的输入组读取保留。

## 1. 要避免的错误

原 `evb_io.c` 在一次前台处理内调用七个 setter。它们不是七个并发线程，问题是一次失败不能撤销前面成功的写入。旧接口在隔离 Host 实际复现：第一个状态写入 ON，第二个写入越界枚举被拒绝，第一次修改仍可读取；Duty=101 也可写入 RTE，直到打包才被拒绝。它们是接口层可复现的问题，不是实车失效报告。

## 2. 一份状态如何走到总线

~~~text
GPIO 写结果 + 三路引脚回读 + 当前毫秒
             ↓ rte_io_run（唯一提交者）
本轮局部 app_actuator_state_t，7 个业务字段
             ↓ app_signal_write_actuator_state
所有字段预检 ─拒绝→ 旧值/有效性/时间/代次不变
             ↓ 通过
既有 RTE 值与元数据（单前台，不新增组缓存）
             ↓ 到期取最新完整提交
rte_prepare_can0_evb_actuator_state + 原 StateChecksum → codec → CanIf
~~~

组发布不主动调度发帧。首次提交前没有可发布的组；不能把初始化默认值当作已测量结果。声明组后，成员的标量读入口保留，不生成七个标量写入口；因此应用不能绕开组提交拼接新旧业务数据。未加入组的标量写入口不变。只保证相同前台上下文中的顺序一致性，不承诺抢占任务或 ISR 并发写。

| 输入或失败 | 业务策略 | 总线上的含义 |
|---|---|---|
| 写成功，pad 可读 | 由 pad 生成 ON/OFF 和 duty 0/100 | 不是实际负载电流反馈 |
| 写失败，pad 可读 | 上报 FAULT，仍给出采样 duty | 不把命令拒绝说成已关断 |
| pad 不可读（含同时写失败） | 上报 INVALID，保留该路 duty 的历史值，首次为 0 | 显式未知；不能把旧值当成新的物理采样 |
| NULL、枚举非法、计数超 255、duty 超 100 | 不提交任何字段，仍使用上一次完整快照 | 首次失败无帧，已有快照则保留其旧计数；本轮不自动修正或重试 |
| CanIf BUSY / OFFLINE | 不撤销已经提交的应用快照 | 不是 RTE 组写失败；沿用 DbcComm 的重试和取数策略 |

`StateCounter=(now_ms/20)&255` 与原实现一致，不是 RTE generation 或线上 ACK 次数。原 full 元数据记录本次组提交时刻而非每路物理采样时间；valid-only 沿用原有空间。保留的 StateChecksum 走原 raw 路径，未增加计算功能。

## 3. 生成合同和取舍

模型 JSON 声明成员及其唯一提交者、失败策略；绑定 JSON 登记未绑定的原始字段名。本轮只支持映射完整的同一周期报文组、无缩放整数/枚举、线字段不超过 32 位；例如三路 duty 有 8 位存储宽度，但 DBC 物理范围只到 100。重复/跨帧/方向错/未覆盖映射/与其他组重叠及未登记的 raw 字段均拒绝生成。组写返回 true 只表示已发布；参数指针不缓存。

参考 [DBC-01 附录 B](../../03-框架设计/通信层/DBC-01-信号数据所有权与APP接口详细设计.md)：参考 AUTOSAR COM 与 classic-platform 的一致交接边界，不搬全量影子缓冲；借鉴 AutoAS 的报文级交接，不把 C 结构体强转成 CAN 字节。线编码仍由 cantools 产生。

## 4. Host 可复验入口

从仓库根目录用以下命令生成并检查；无关产品用各自 JSON 的 check 核对。测试目录下从工具目录执行 `python -B -m unittest discover -s tests -p "test_*.py" -v`。

~~~sh
python -B tools/can_dbc_tools generate src/tasks/cvm0146_evb/config/cvm0146_evb.json
python -B tools/can_dbc_tools check src/tasks/cvm0146_evb/config/cvm0146_evb.json
~~~

- 首次无组、NULL、非法首/中/末字段：检查旧值与元数据不变。已发布后连续失败仍可发送先前完整组。测试用非零 StateChecksum 检查原始字段保留。
- 黄金线值：三路 FAULT、ON、INVALID，状态计数 255，duty 100/50/0，raw checksum 0x6A → `36 FF 64 32 00 00 00 6A`。计数从 255→0 是合法提交。
- `BUSY/OFFLINE` 在发送出口注入，单独检查已接受的组不会回滚；GPIO 假设备检查首轮失读、写错而读成功、随后读失败保持历史 duty。
- 不在 EVB 上人为制造负载短路、过温或 Bus-Off。目标编译、MAP 对比、硬件抓包结果须与本候选相对应，不能拿 DBC-02 的板测充当 DBC-03 实板证据。

## 5. 验收记录（2026-12-29）

| 层级 | 本轮实测 | 未覆盖的边界 |
|---|---|---|
| 配置工具与生成物 | 从工具目录运行 unittest，全套 67/67，0 失败、0 跳过；EVB、TurnLamp、Body Demo 三个正式 JSON 的 check 全部为 up to date。保存并重新打开可保留 TX 组和 raw 字段声明。 | GUI 本轮未增加组编辑页面。 |
| 生成后 C 与产品 | EVB 生成后端到端测试通过；额外以 GCC 短枚举 ABI 及严格 C99 验证。Body Demo 26 native + 26 short-enum 场景通过；TurnLamp 的按钮与总线两项通过。 | Host GPIO 失败注入不等于板上真实电气故障。 |
| Keil AC6 目标 | 与相同预设的 DBC-02 目标比较：0 错误 / 0 警告；ROM 205360 B（+240 B），RAM 15528 B（不变），其中 rte_store 656 B（不变）。 | 目标为隔离 EVB 验证预设，不能外推所有配置、运行时栈深或最坏时延。 |
| EVB / CAN 抓包 | 独立 EVB，Kvaser 两通道以 500 kbit/s 独占抓包：RX 806、TX 148、0x180 247 帧、无错误帧，全部 0x180 为标准数据帧且 DLC=8。8 种组合与两类超时、安全关闭通过。 | 没有实物功率负载、人工 S2 操作或物理故障注入；不宣称 Bus-Off、存储或 UDS 通过。 |

### 5.1 台架验收边界与结果

- 与 AC6 最终候选的 1057 个 C/H/汇编/链接输入逐字核对；目标 HEX SHA-256：`05e1b5baa2e46e86c4fbbbcaddd0d501697105f081f09ecc0f9c0701c014b508`。
- 1 MiB PFlash 烧录前双读一致；仅一次烧录 Bank0，目标 HEX 定义 205360 B，206848 B 扇区边界内 1488 B 未定义区域保留。保护字及其他 Bank 未变；全 PFlash 读回与预期逐字相等，SHA-256：`3bfafd346e0a747836c84553d81cbbaa1251e0d60b78fcfccf44412dcf696f77`。未操作 DFlash、EEPROM 或 COM5。
- CAN0 的 0x180 所有 247 帧均为标准 8 字节数据帧。三路状态与对应 duty 均一致（OFF/0、ON/100）；预留 StateChecksum 为 0。246 个相邻计数差均为 1，含 255→0 回卷。周期最小/中位/最大为 19.76/20.02/20.27 ms。
- 8 种有效 ON/OFF 编码 `00/01/04/05/10/11/14/15`、无授权拒绝、部分 INVALID 请求不污染合法路均通过；保持授权时命令超时后的首个全 OFF 约为最后一条 0x100 后 204 ms，保持命令时授权超时后的首个全 OFF 约为最后一条 0x251 后 610 ms。这是 Host 单调时钟的近似观测，不代表精确物理边沿。终场连续 13 帧均为全 OFF。
- 物理 GPIO 写失败/读回失败、人工 S2 以及实际功率负载未在本次台架验证；故障路径的证据来自 Host 注入，不从正常 CAN 抓包外推真实硬件性能。
