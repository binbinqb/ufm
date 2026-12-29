# DBC-05：信号组图形配置验收

**范围**：以 DBC-04 本地提交 `d8da39c` 为基线，仅改 CAN DBC 工作台。目标是让工程人员不手改 JSON 就能维护信号组，同时保持 CLI、生成代码以及产品通信行为不变。工具的常规用法见 [DBC 工作台说明](../../../tools/can_dbc_tools/README.md)。

## 1. 验收使用的三组实际配置

| 产品 / 组 | 在界面中选择什么 | 不能丢的约束 |
|---|---|---|
| CVM0146 EVB / `actuator_cmd` | 接收组，同一 CAN 报文内的业务成员 | 允许同帧子集；不得加入另一个通道或另一条报文的成员；不填写生产者。 |
| CVM0146 EVB / `actuator_state` | 周期发送组，生产者 `rte_io_run` | 选齐本报文已映射业务成员；`StateChecksum` 是已有的未映射 raw 来源，须显式声明，不替用户推断；拒绝写入时保留上次完整状态。 |
| Body Demo / `button_event` | 事件组，生产者 `demo_event` | 全部线字段均须绑定；拒绝 raw 后备和周期保留策略。软件受理不是硬件实际发送完成。 |

配置工具校验生产者标识及组成员所有权，不会证明同名产品函数确实是唯一调用者。改名、建立独占组或删组后，需要检查手写 APP 调用点及相应目标构建。只编辑工具本身，不需要改变现有产品接口。

## 2. 一次编辑如何生效

~~~text
桌面“信号组” → 选类型、通道和报文 → 勾选有序成员、填写 TX 生产者
                                        │
             检查映射并预览 ──────────────┤ → 临时副本 → 生成器 → 只读 C/H
             应用到草稿 ──────────────────┘ → 同一映射校验 → Session 草稿
             取消 → 未应用的本次编辑丢弃，先前成功的草稿仍保留
             保存 / 另存为 → 再次核对组与报文 → 工程 + 绑定 + 信号模型 JSON
             生成 C → 单独操作，不随检查或应用提前写文件
~~~

组定义随信号模型保存，`tx_group_raw` 随产品绑定保存。改名或删除须同步处理本组的 raw 声明，其他组、信号、枚举和映射不随之删除。报文被禁用、方向或周期改变后，原先有效的组可能已经不再成立，不能把旧预览当成当前校验结果。

## 3. 验收记录

| 检查 | 方法 / 结果 |
|---|---|
| 三类组的正式生成预览 | Host 通过。用两个产品的三个既有组，在桌面桥接入口发起预览，返回文件内容逐项对照同一工程的正式生成结果；工程、模型和绑定文件未写入。 |
| 编辑及拒绝语义 | Host 通过。覆盖 RX 子集、TX 改名/删除/重建、事件另存为、重开；重复组名、非法生产者、缺失/重叠或错向成员、跨报文、错误策略及 raw 均须拒绝。已应用的草稿不被后续拒绝覆盖。 |
| 保存前配置失效 | Host 通过。将事件报文改为周期报文后，保存和另存均被拒绝，原三个文件保持不变。 |
| 原有产品 | EVB、Body Demo、TurnLamp 三项 CLI `check` 全部报告 up to date，无需更新已有生成物。 |
| 测试规模 | 工具 Host 套件共 73 项通过，包括新增的 5 项图形桥接及保存回归；新增 JavaScript 通过 Node 语法检查。 |
| 功能独立审查 | PASS。79/79 份既有生成文件一致；另有 39 个非法请求及 4 条保存二次校验路径通过；原生 WebView2 检查三类组的创建、查看、修改和删除。独立审查计数不与 73 项套件相加。 |
| 界面及规范独立审查 | PASS。以 Chrome 和桌面 WebView2 走查界面；84 份既有生成文件逐字节一致。修正了弹窗快捷键和慢预览返回的竞态：请求一发起即锁住本组表单，不显示与当前字段不符的旧代码。 |

没有改 MCU 代码、SDK、寄存器头或生成模板。本项不声称重新完成 AC6 编译、实板抓包或带载验收；DBC-02～04 的实板结果属于各自版本。界面截图和临时工程不纳入 Git。

## 4. 复验入口

从仓库根目录运行：

~~~powershell
Push-Location tools/can_dbc_tools
python -B -m unittest discover -s tests -p test_groups.py -v
python -B -m unittest discover -s tests -v
Pop-Location
python -B tools/can_dbc_tools check src/tasks/cvm0146_evb/config/cvm0146_evb.json
python -B tools/can_dbc_tools check project/evb_body_demo/config/evb_body_demo.json
python -B tools/can_dbc_tools check project/turn_lamp/config/turn_lamp.json
~~~

界面走查入口：`python -B tools/can_dbc_tools gui project/evb_body_demo/config/evb_body_demo.json`。选择“信号组 → button_event → 检查映射并预览”，在 `rte/app_signals.h` 检查实际生成的 `app_signal_request_button_event`。需要验证保存和生成时使用隔离的产品目录，不覆盖原产品工程。
