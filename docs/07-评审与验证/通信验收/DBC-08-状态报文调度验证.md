# DBC-08 · 最新状态加发与两档周期验证

验证对象：CVM0146 EVB Body Demo / Classic CAN / CAN0。比较基线：`875c17dd`（DBC-07）。本页记录新增场景的判据，不复用硬件日志冒充实板证据。三产品执行入口见[统一放行标准](DBC-08-三产品回归与生成物放行.md)，接口及配置见[调度设计](../../03-框架设计/通信层/DBC-08-周期状态加发与切档.md)。

## 为什么要同时观察两个 CAN ID

`0x181` 是边沿，`0x182` 是当前状态。一次 S4 切换可以各出现一帧，但不允许 `0x182` 同一发送轮因“事件 + 周期”提交两遍，也不允许下一周期再次发出旧 `0x181`。观察到 TX 软件受理不代表控制器已发或对方已 ACK。

| 测试 | 起点/输入 | 通过条件 |
|---|---|---|
| Host `tx_schedule` | 100 ms 周期，距截止 1 ms 连续两次 request；中间更新序号 | 零 elapsed 不发；到期共一次，入参为 replaceable、新序号 |
| 同一测试 | Send 返回 BUSY，切到 50 ms 再 request；下一次返回 OFFLINE，期间继续改序号 | 不绕过 10/50 ms 退避；重试从最新 RTE 快照打包，不缓存原帧 |
| 同一测试 | 50→100，在第 99 ms 同档重设，尝试 0、51 和 65586 | 不重置原倒计时；65586 不可窄化成 50；第 100 ms 发一次 |
| 同一测试 | 禁用期间 request、选 50 档、推进 UINT32_MAX；重新启用后再跨多个周期 | 禁用不发；启用首轮按原合同发；长延迟只发一次，余数 45 ms；重新 Init 后为 100 ms |
| Host `tx_schedule_mode` | 从接近 32 位回卷处初始化；本地消抖后按 S4；观察替身 CAN 帧序列 | 单独的一次 ButtonEvent 和一次 ButtonState；状态帧两字节中的选择模式为 REMOTE，49 ms 无新状态、再 1 ms 恰好一次 |
| 配置与 GUI 后端 | 编辑基础周期、RX/OFF、组选配；保存副本，重开、预览并生成 | 暂时非法值能改回；非法项目不能保存或生成；未 opt-in 的 API 不出现，预览与实际生成一致 |

### 本轮 Host 结果

Body Demo 默认产品实际前台、RTE、DbcComm 与 CanIf 均参与，板级 I/O 用 Host 替身。28 个场景分别用 native enum 和 `-fshort-enums`，**56/56 通过**；包括两项新场景、旧边沿队列、通道断档、超时、PWM/ADC 失败、按键消抖。生成工具 Host 回归，最终冻结 C3 全量 99/99 通过。独立代码审查还发现并修正周期宏与应用枚举常量/别名的命名冲突：补充四种碰撞负例，组管理会话测试 8/8 通过，三正式产品生成物逐字节不变。冻结候选另跑新增两项场景，两种 ABI 共 4/4 通过。此结论不包含硅片时序或真实 CAN 接收。

在仓库根目录执行（不需硬件）：

```powershell
python -B project/evb_body_demo/tests/run_host.py --case tx_schedule --case tx_schedule_mode
python -B project/evb_body_demo/tests/run_host.py
$env:PYTHONPATH = "tools/can_dbc_tools"
python -B -m unittest discover -s tools/can_dbc_tools/tests -p test_groups.py
python -B -m can_dbc check project/evb_body_demo/config/evb_body_demo.json
```

### 目标构建与空间

在独立目录重新生成工程并用 AC6 编译，五个预设均 0 错误、0 警告；构建依赖抽取 381 个不同输入。相对 DBC-07，三个正式产品的 MAP 变化如下。注意：未选配不代表共享调度器的机器码完全相同。

| 预设 | ROM 变化 | RAM 变化 |
|---|---:|---:|
| CVM0146 EVB | +64 B | 0 B |
| TurnLamp | +56 B | 0 B |
| EVB Body Demo | +684 B | 0 B |
| Body Demo 受管 / 冷启动角色 | 各 +680 B | 各 0 B |

默认 Body Demo HEX SHA-256：`f3259661211b5a19fbc414722ce352aa461e3d362c713161369219ef25e035b3`。这些数字属于编译和链接证据，不表示板上已运行。

### 产物与实板的放行边界

- Body Demo 允许的生成物差异仅为 `dbc_binding_can0.[ch]`、`rte/app_signals.[ch]`、`rte/rte_types.h`、`rte_comm.c`。CAN0/1 codec、CAN1 绑定、路由过滤、Keil 工程与另外两个正式产品的生成物不在变更范围。
- 正式产品以各自 JSON 重生并做逐字节核对，不能以“第二次 generate 没变化”替代与受控基线的对照。五个正式/受管预设的编译和 MAP 独立记录，不能用其中一个产品代表其余产品。
- EVB 实总线上应分别记录 LOCAL 和 REMOTE 稳态的时间戳、切换时两个 ID 对应操作的线值及次数。截断窗口不计入稳态间隔。若无同轮控制点，不把一次普通按键的实板抓包当成同轮碰撞证据；该边界由受控 Host 完成。
- 本页无实车或功率负载结论，不据 Host 通过声称实板通过。目标构建和台架结果以本轮另行记录的证据为准。


## 最终双审与统一放行

主候选 C3 与放行工具最终清单经两名独立审查，功能、代码规范均 PASS。两种枚举 ABI 各运行 20,037 步独立调度模型及 3,201 次 CAN 软件提交对照；三产品生成物 68/68 文件与当前受控输出逐字节一致，未启用新策略的四套既有配置 84/84 与旧工具生成一致。统一放行 19/19 步，Host PASS、Target PASS（5 套 AC6），BOARD NOT_RUN（该命令不操作硬件）；DBC 工具 99/99，自检 6/6，Body Demo 70 独立场景双 ABI 共 140 次，TurnLamp 2/2。编译选项变化、关键用例缺失或目标证据不匹配时拒绝放行。

## 独立 EVB 台架结果（部分通过）

两次编程前 1 MiB 读回均与 DBC-04 已知试验镜像相同。一次 Bank0 正常 APP 编程只更新 48 个 2 KiB 扇区；整片 1 MiB PFlash 回读 SHA-256 3a43f6671f09de417563875fddf4bdccfdc74a514dab9cf4bfc56fc1f9679854 与预期一致，未操作其他 Bank、DFlash 或 EEPROM。

仅监听约 180 秒，两段共 9401 帧、零错误帧及异常长度。CAN0 0x182 共 1807 帧，LOCAL 稳态 1781 帧、1779 个相邻间隔为 100.04～100.20 ms，两段中位均为 100.10 ms。没有观察到 S4 物理边沿或 0x181 事件，故 **50 ms 模式、状态加发、独立事件实板补验待完成**，仅保留 Host 验证结果；补测无需再次烧录。无实车/功率负载或硬件故障验证结论。
