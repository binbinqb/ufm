# can_dbc_tools

## 与 tools/prj 的职责边界

本工具只负责 CAN 通信内容：通道、DBC、报文与信号、应用信号组与 RTE、控制器参数与邮箱/RX 预算，以及输出目录内的全部生成物。工程骨架（`project.json`、`config/project.config`、`config/board.json`、引脚、SCT、Keil `uvprojx` 与生成清单）由 [tools/prj](../prj/README.md) 独占。

标准工程中使用 `project/<工程名>/config/can/can.json` 作为本工具工程文件，把 `output` 指向 `../../generated/can`（相对 `can.json` 所在目录）；`hardware_profile` 填 `standard` 时不产出产品专用硬件配置和 Makefile 对象。两个窗口各自独立启动，不互相调用；`tools/prj` 只把 `generated/can` 下已存在的 `.c` 与头文件目录纳入编译分组，不改写或删除本工具产物。

历史工程仍可使用旧工程路径、`evb_body_demo`、`turn_lamp` 与 `cvm0146_evb` 配置，其 Makefile 路径更新仅适用于历史工程。

## 事件信号组（DBC-04）

以 [Body Demo 应用模型](../../project/evb_body_demo/config/signals.json) 的 button_event 为例。在 groups 中配置 direction 为 out、producer 为 demo_event、on_reject 为 drop，members 按应用字段名列出完整载荷。工程中对应 TX 周期须为 0。事件组禁止 tx_group_raw 回填，禁止跨帧、缺项、重复提交者和交叉占用。只支持不带缩放和偏移的整数及枚举，线宽至多 32 位。事件枚举中名为 INVALID 的选项不可提交。

~~~sh
python -B tools/can_dbc_tools generate project/evb_body_demo/config/evb_body_demo.json
python -B tools/can_dbc_tools check project/evb_body_demo/config/evb_body_demo.json
~~~

生成的 app_signal_request_button_event 接收完整的 app_button_event_t。每次调用最多请求一次，成员只读上次软件受理的值。可在[信号组窗口](#dbc-05在工作台管理信号组)或原 JSON 中配置，producer 供生成接口说明与调用点审查使用，C 链接器不会限制调用者。

## 周期发送信号组（DBC-03）

EVB 的 `actuator_state` 是可选的整组发布接口；模型声明 `direction: out`、唯一前台提交者 `producer`、失败策略 `on_reject: keep_last` 和有序成员。绑定文件中的 `tx_group_raw.actuator_state` 只登记未绑定的线字段，例如保留原始来源的 `StateChecksum`。二者分别回答“应用发布什么”和“剩余哪一位由旧线格式负责”。在“信号组”窗口或原 JSON 中编辑；保存、另存会同时保留模型和 raw 来源。

- APP 提供本轮局部结构体并调用 `app_signal_write_actuator_state(&state)`。成功只表示进入 RTE，不代表已打包、已入 CanIf 或对端收到。
- 仅同一启用周期 TX 帧、完整覆盖该帧已映射字段且互不重叠。首版支持不带缩放/偏移的整数和枚举，线宽不超过 32 位；浮点、缩放量、事件和跨帧组拒绝生成，不静默退化为散写。
- 声明独占组后，七个成员仍可分别读取，但不再生成各自的写接口。未配置发送组的产品不变。首次发布前不发送初始值；发布失败不改上一份快照、有效性、代次或时间戳。
- 在同一前台顺序中校验后直接写现有 RTE；没有常驻组镜像，也不保证 ISR 或多线程并发安全。

## 接收信号组

在应用模型 JSON 中与 signals 同级配置 groups。可参考 src/tasks/cvm0146_evb/config/cvm0146_evb_signals.json 中的 actuator_cmd。接收组的 direction 为 in，members 按结构体字段顺序列出应用信号名。组名应避开信号名、signal_id、signal_status 和 count。所有成员须来自同一通道的同一接收报文。“信号组”窗口可选择同帧成员并预览实际生成的接口。

运行 python -B tools/can_dbc_tools generate src/tasks/cvm0146_evb/config/cvm0146_evb.json 后，用相同参数将 generate 换为 check 核对产物。APP 包含 app_signals.h，在前台调用 app_signal_read_actuator_cmd(&cmd, NULL)，只在返回 true 时使用 cmd。无组的工程保持原有接口。

[CAN-13 六模块统一配置](../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-13-六模块配置与生成.md)　Body Demo 打开「CAN 硬件配置 → 配置通信栈」，设置停机预算、探针请求用户和 CAN0 NM 参数。保存并生成后由构建开关选择矩阵。

[UFM CAN / RTE 设计与验收](../../src/mid/dbc/DESIGN.md) · [工具实施计划与生成 C 规范](ROADMAP.md)

Classic CAN DBC → cantools C codec + `DbcComm` bindings, with a small desktop editor (pywebview).

### CAN 硬件配置

重选当前 DBC 会保留报文覆盖项。替换为不同文件时保留控制器、默认超时和保留 ID，重置报文覆盖项。请核对本机节点、报文方向和信号绑定。硬件页分别显示试算结果和正式硬件约束，生成前仍需校验完整工程。详见 [CAN-09.7 评审](../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-09.7-配置工具收尾与架构评审.md)。

[CAN-09.5 操作说明](../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-09.5-图形化硬件配置.md) · EVB 与 Body Demo 支持工程级 `rx_budget`，每路 1～16，默认 16。选择“按产品配置”后，点击“应用预算到工程”写入草稿。保存、生成后才更新正式文件。诊断覆盖和命令行 `--rx-budget` 只用于试算。

打开 EVB 工程，选择“CAN 硬件配置”，核对各口 RX、TX、诊断地址、候选邮箱与掩码。预算 5 时 CAN0 的 0x100 和 0x110 共用 MB2。保存工程后可单独点击“导出候选 C/H”。四个候选文件保存在独立版本目录，现有产品生成流程不变。详见[预览模型](../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-09.1-硬件对象与报文配置预览.md)和[导出说明](../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-09.2-隔离导出配置.md)。

```powershell
python -B tools/can_dbc_tools gui src/tasks/cvm0146_evb/config/cvm0146_evb.json
python -B tools/can_dbc_tools hardware src/tasks/cvm0146_evb/config/cvm0146_evb.json --rx-budget 5
python -B tools/can_dbc_tools hardware-export src/tasks/cvm0146_evb/config/cvm0146_evb.json --rx-budget 5 -o outputs/can092/evb
```

## 使用

从仓库根目录运行（默认工程为 `tools/can_dbc_tools/cvm0146.json`）：

```powershell
python tools/can_dbc_tools validate   # 只校验工程
python tools/can_dbc_tools inspect    # 列出报文计划
python tools/can_dbc_tools generate   # 生成/更新到工程 output 目录
python tools/can_dbc_tools check      # 生成物过期或有多余旧文件时返回 1
python tools/can_dbc_tools gui       # 桌面界面（也可双击 start_gui.bat）
```

命令行只需要 `requirements.txt`（cantools、Jinja2）。图形界面另需
`pip install -r tools/can_dbc_tools/requirements-gui.txt`（pywebview ≥ 6；Windows 上使用系统自带的 WebView2 Runtime）。

`cvm0146.json` 里每个 `buses` 条目对应一路 CAN 通道：`channel` 0..3、`dbc`（相对工程文件的路径）、`node`（本机节点名）、
`encoding`、`timeout_ms`、`reserved_ids`，以及可选的 `messages`（按报文覆盖 `direction` / `period_ms` / `timeout_ms`）。

## CVM0146 开发板 CAN0/CAN1 设计

依据开发板快速入门（CVA-CVM014x-EVK-003 v2.0）设计的板级 DBC：

- `src/tasks/cvm0146_evb/config/cvm0146_evb_can0.dbc`（控制/执行/诊断）
- `src/tasks/cvm0146_evb/config/cvm0146_evb_can1.dbc`（遥测/输入/心跳）
- 工程配置 `cvm0146_evb.json`（节点 EVB，17 条报文；输出到 `src/tasks/cvm0146_evb/generated/`，暂不替换 bench 的 `generated/`）
- 设计说明与覆盖矩阵见 [EVB 产品说明](../../src/tasks/cvm0146_evb/README.md)

该设计覆盖 20~1000 ms 周期与事件帧、DLC 1/2/4/8、标准/扩展帧、Intel/Motorola、signed、scale、
value table 的 Off/On/Fault/Invalid 状态、重复信号名、32 bit 信号、请求/响应和心跳/link-lost 等场景。

## 可视化编辑应用信号

从仓库根目录直接打开 EVB 示例。

```powershell
python tools/can_dbc_tools gui src/tasks/cvm0146_evb/config/cvm0146_evb.json
```

1. 点击工具栏的 **RTE 信号**。左侧按名称、类型、报文或方向筛选。右侧编辑应用名称、类型和整数默认值。枚举成员用逗号分隔，默认值使用从 0 开始的下标。
2. 新增内部信号时保留“内部信号”。绑定通信时选择接收或发送，再按 CAN 通道、报文名或 DBC 信号名搜索。只有启用的报文可选，已占用的字段会禁用。选中字段会匹配数据类型。
3. 枚举表每行左边是总线原始码，右边选择对应的应用枚举。接收允许多个原始码对应一个枚举，发送要求一一对应。
4. 点击 **应用到工程** 暂存修改。校验和代码预览读取当前草稿。**保存** 写入 JSON，**生成 C 代码** 会先保存。取消仅放弃本次弹窗内的改动。
5. 普通工程首次添加信号后会创建同名的 `_signals.json` 和 `_bindings.json`。RTE 工程另存为时会复制这两份配置，遇到同名文件停止保存。DBC 和代码输出目录仍指向原位置，生成独立副本前请调整输出目录。

### 当前 GUI 与 JSON 的边界

| 配置 | 现在如何设置 |
|---|---|
| 信号名称、类型、整数默认值、单一映射、原始码映射 | 在 RTE 信号窗口编辑。新建 RX 枚举时核对成员和原始码，缺项时先补齐枚举成员 |
| 接收组、周期发送组、一次性事件组 | 在“信号组”窗口编辑、校验、预览；原有 JSON 格式继续支持 |
| 共享枚举 | 在应用模型中为同组信号填写相同的 `enum_group` 和有序 `values`。现有组为 load_request、load_state、button_state |
| 状态存储 | 在应用模型配置 `status`。内部和 TX 可用 full 或 valid。RX 使用 full，同一报文共享状态 |
| 一个信号绑定多个 TX、应用单位换算、首次偏移 | 尚未提供配置。DBC 自身的比例和偏移由编解码处理 |

编辑 JSON 前先保存界面草稿，修改后重新打开工程。改绑时核对组名、成员顺序、默认值和原始码，尤其注意改变数据类型或方向时不兼容的设置可能被移除。详细验收安排见[实施计划](ROADMAP.md)。

## EVB 轻量 RTE

在 CVM0146 配置开启 `CONFIG_CANIF=y`、`CONFIG_DBC=y` 和 `CONFIG_EVB_RTE=y`。
RTE 优先于旧 bench，启用后会按 EVB 数据库周期发送，原 bench 的手动 send 命令停用。
CVM0146 配置已开启 RTE。EVB 工程共生成 20 个文件。

### 实板回归

Kvaser Hybrid CH1 接 CAN0，CH2 接 CAN1，均为 500 kbit/s，串口 COM4。仓库根目录运行
`python scripts/check_cvm0146_rte.py --run-evb`。脚本使用正常收发，结束时发送 `CANIF tx 0` 暂停两路 DBC 周期发送，再释放通道。
重新接入能应答的总线后用 `CANIF tx 1` 恢复，复位也会重新启用周期发送。

CAN1 的 0x251 心跳需设置 Authority=1，CAN0 的 0x100 请求需设置 OutputsEnabled=1。
远程 Load0/1/2 分别控制 LED_R/G/B。指令超时 200 ms 或心跳超时 600 ms 后撤销远程使能。S2 消抖后可独立点亮 LED_R。S3 按住时由 POT1 调节另一颗 RGB 灯的红色 PWM，松开后按有效且获授权的远程 Manual 请求控制。
CAN0 的 0x180 返回 GPIO 回读，0x181 电流有效性为 NoSensor。CAN1 的 0x210 返回两路电位器和电池电压。


- [应用模型](../../src/tasks/cvm0146_evb/config/cvm0146_evb_signals.json) 定义 60 个信号。类型支持 bool、固定宽度整数、float 和从 0 连续编号的 enum。default 填整数，枚举填下标。初始化时读取得到默认值，返回 false。
- [通信映射](../../src/tasks/cvm0146_evb/config/cvm0146_evb_bindings.json) 的 model 路径相对映射文件。in 由接收适配器写入，out 由应用写入，未映射的信号供本地模块读写。每个信号最多绑定一次。没有 model 的旧映射仍生成直通接口。
- 枚举默认按 DBC 标签匹配。映射项可加 `"raw_values":["ON","OFF","BLINK","INVALID"]`，数组位置为总线原始码，字符串为应用枚举名。TX 要求一一对应。当前要求完整的无符号 DBC 枚举表，数值类型须与生成器推导类型一致。
- 带比例或偏移的 TX 信号若要直接发送 DBC 原始整数，可在映射项加 `"raw": true`。此时应用模型类型必须与 DBC 推导的整数存储类型一致（例如 uint16_t），`rte_comm.c` 直接把 RTE 值交给 pack，不再调用 `encode` 或缩放函数。范围仍按 DBC 位宽检查，例如一位 uint8 信号的值 2 会被拒绝。`raw` 只适用于方向为 out 的整数信号，不能用于枚举、浮点或接收信号。转向灯电压用它保持 0..5000 mV 原值和 0xFFFF 无效码。
- 业务只包含 `app_signals.h`。仅在单线程前台使用，每个本地信号安排一个写入者。读返回有效性，超时保留上次值和时间戳。业务枚举 INVALID 和通信超时分别处理。写成功仅代表本地存储更新。
- EVB 初始化调用 `app_signal_init()`。前台依次推进 DbcComm RX 超时、分发 CanIf RX、更新应用时钟、运行应用、处理 DbcComm 周期 TX 和 CanIf TX。RX 报文校验通过后立即发布，应用状态保留原始接收时间，无需 `comm_service` 缓存或全信号轮询。
- 无 CAN 的业务可单独编译生成目录 `rte/app_signals.c`，加上 `rte/` 头文件目录，不依赖 CanIf、DBC 或编解码代码。

## 生成物

每个通道单独一套文件，文件名直接带通道号：

| 文件 | 内容 |
| --- | --- |
| `dbc_generated_canN.h/.c` | 该通道 DBC 的 cantools 编解码代码（`dbc_generated_canN_*` 类型/函数前缀） |
| `dbc_binding_canN.h/.c` | 该通道的 DbcComm 绑定：`dbc_canN` 实例、报文数据/计数/超时/发送函数 |
| `dbc_bindings.h/.c` | 所有通道的汇总入口：`dbc_bind_init/run/receive`、`dbc_bind_enable_rx/tx`、`dbc_bind_rx_enabled/tx_enabled` |
| `Makefile` | 生成目录的构建清单 |
| `comm_signals.h/.c` | EVB 的通信信号目录和访问函数 |
| `rte_comm.h/.c` | EVB 的 RX 发布、失效和 TX 快照映射 |
| `rte/app_signals.h/.c`、`rte/rte_types.h`、`rte/rte_internal.h`、`rte/Makefile` | 独立应用接口、存储、类型、内部声明和构建清单 |

- 即使多路共用同一个 DBC 文件，也按通道各生成一份带各自前缀的 codec，避免符号归属不清。
- 每通道绑定提供 `dbc_canN_bind_init/run/receive`、`dbc_canN_bind_enable_rx/tx`、`dbc_canN_bind_rx_enabled/tx_enabled`。
- 收到方向的报文导出 `canN_<msg>`（最后一次有效值）、`canN_<msg>_valid_count`、`canN_<msg>_invalid_count`、`canN_<msg>_timeout()`；
  发送方向导出 `canN_<msg>` 与 `canN_<msg>_send()`。
- EVB 使用 `dbc_bind_rx_elapsed()`、`dbc_bind_receive_timed()` 和 `dbc_bind_tx_elapsed()`。保留的 `dbc_bind_run()` 是 1 ms 兼容入口，同一实例不可叠加两种调度。
- `generate` 先完整渲染再写文件；只覆盖带生成标记的文件，并清理不再属于当前计划的旧生成文件（其他文件一律不动）。

## 图形界面

界面是 `can_dbc/webui/` 下的静态页面，经 pywebview 暴露 `window.pywebview.api`，与 `can_dbc/session.py` 的工程状态交互；
窗口初始 1220×800、最小 960×600。界面字体 13px（Segoe UI / Microsoft YaHei UI），代码与数据区使用 Consolas 13px。

独立 RTE 存在输出目录的 `rte/` 子目录中；`rte_comm.c/.h` 留在通信生成目录，负责报文与业务值转换。标准工程由 tools/prj 发现这些文件并更新 Keil 分组，本工具不写 uvprojx。

- 同一语义的枚举可用 `enum_group` 共用一个类型（例如负载请求）。组内的 `values` 名称和顺序必须相同，旧业务类型和常量保留为别名；线上编码继续由每个信号的 `raw_values` 定义。
- 每个映射 RX 报文只保存一份有效性、更新序号和接收时间，同帧字段共享。不需要更新时间或序号的本地/TX 信号可配置 `"status": "valid"`；读取时仅 `valid` 有意义，其他两项为 0。默认 `"status": "full"` 保持原接口行为。

## CAN-09.3 正式配置

Body Demo 的 hardware_profile 为 evb_body_demo，正式 generate 会同时输出 can_cfg.c/h、canif_cfg.c/h 和 Makefile 对象。默认每路 16 个接收邮箱预算，CAN0/1 均须有 RX。未选择该配置的工程仍沿用原生成流程。候选导出与正式生成互相独立。

```powershell
python -B tools/can_dbc_tools generate project/evb_body_demo/config/evb_body_demo.json
python -B tools/can_dbc_tools check project/evb_body_demo/config/evb_body_demo.json
```

## DBC-05：在工作台管理信号组

从工具栏 **信号组** 打开编辑器；在“已有组”选择记录或“＋ 新建组”。基础信号名、类型以及与 DBC 线字段的绑定仍在 **RTE 信号** 编辑，不在此处重复声明。未建立具名模型的旧工程保持原样，不自动转换。

1. 选择组类型、通道和报文。接收组可勾选同一帧内的一部分业务字段；发送组必须选齐本帧已映射字段，并填写唯一生产者。成员按勾选顺序排列；取消勾选后重新勾选会将该成员移至末尾。
2. **周期发送**使用已有 `keep_last` 契约，未绑定线字段必须逐项确认其既有 raw 来源。例如 EVB 的 `actuator_state` 应保留 `StateChecksum`。**事件**使用 `drop`，不允许 raw 后备；例如 Body Demo 的 `button_event` 必须完整绑定，受理不代表硬件完成。
3. **检查映射并预览**在临时副本上执行正式生成器，可查看实际类型、访问函数及绑定实现；不会写文件或改变工程草稿。**应用到草稿**通过同一分组校验后更新内存。取消不提交本组；保存或另存工程时才写 JSON。生成 C 仍是独立操作。
4. 改名会迁移本组 raw 声明，删除组会删除该声明，不删除信号或映射。发送组建立、改名或删除可能改变公开 C 函数：请检查手写 APP 生产者的调用点，重新生成并构建目标。

存储边界不变：`groups` 属于信号模型，`tx_group_raw` 属于产品绑定。没有引入新的工程格式、固件缓冲或运行时层。

## CAN-09.4 接收策略

hardware_profile 也支持 cvm0146_evb 和 turn_lamp。前者按 CONFIG_UDS 选择带诊断或无诊断的表，生成 canif_tables.c/h 避免与产品适配器重名。后者仅允许 CAN0 发送，生成显式关闭接收邮箱的调用。

## CAN-09.6 控制器配置

[控制器参数与板级绑定](../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-09.6-控制器参数与板级绑定.md)。在 CAN 硬件配置中分通道选择波特率、目标采样点、TX 邮箱数和 IRQ 优先级。选择后直接进入工程草稿，校验并生成 can_cfg.h。诊断试算不会改变产品开关。


## DBC-06：替换矩阵前，核对应用与生产者

**不要直接覆盖当前 DBC。** 把新版另存（例如 `can0_revB.dbc`），保留旧版。选中实际 CAN 通道，点击工程中的 DBC 文件名并选择新版。窗口只比较、校验：不改项目、绑定、模型或生成目录。

| 报告内容 | 该怎么处理 |
| --- | --- |
| CAN ID、标准/扩展帧、DLC、起始位或字节序变化 | 核对 ECU、过滤及线格式；工程校验通过后可确认替换。 |
| 已绑定信号的单位、比例、偏移、范围、位宽、有符号性、枚举含义或初值等变化 | 逐项比对旧值和新值、所列 APP 名/信号组/生产者；即使同名且 C 能生成，也不代表业务仍正确。只有核对调用方与换算后，才勾选独立的业务复核确认。 |
| 报文节点/收发方向、原始与生效周期、信号接收节点变化；组内显式 raw 字段变化 | 核对该通道及生产者。例如事件组不能因矩阵更新悄悄转为周期组。原节点及消息覆写不会自动放弃或重置。 |
| 节点缺失、悬空绑定、组不完整、生产者不符、保留 ID/硬件配置冲突等阻断 | 不可应用。先取消，在旧工程移除或调整确实不再适用的组和映射，再选新矩阵；若新旧接口无法同时存在，复制一份工程、配套绑定及模型，显式完成迁移，再运行 validate、生成比对及 APP 测试。不要通过删除整套配置规避错误。 |

**例**：EVB 的 `EvbActuatorCmd.BlinkPeriodMs` 从 ms 改成 s，同名不会自动重算产品逻辑；`EvbActuatorState.StateChecksum` 虽非 APP 映射，却由发送组的 raw 生产者负责，同样要核对。若仅把报文搬到新 CAN ID 且无路由冲突，则不必重建全部绑定。

确认只替换草稿中的一个 DBC 路径。超时、方向等消息覆写、控制器配置、其它通道和未保存的 RTE 草稿均保留。**保存工程**与**生成 C**仍是两步。预览后工程/草稿或依赖文件被改动，确认失效；已接受的新 DBC 在本会话保存/生成前被外部覆盖，会被拒绝，需要还原已审文件后重新选择独立新版。

**命令行（只读）**：在仓库根目录运行：

```text
python -B tools/can_dbc_tools compare-dbc src/tasks/cvm0146_evb/config/cvm0146_evb.json --channel 0 --dbc path/to/can0_revB.dbc
```

返回 0 表示当前候选通过结构校验，不是业务批准；返回 1 请查看 JSON 的 `errors`；参数/工程读取失败返回 2。通道号是物理 CAN 号，不是界面列表行号。同路径只校验当前文件，**不能证明相对旧版没有变化**。工具不持久化历史矩阵、不修改 Excel/DBC，本会话外直接替换磁盘文件应从 Git 或备份取出两版重新比较。

## DBC-07 生成失败如何恢复

平常仍用原来的 GUI「生成」或 CLI。失败后不要先删 `.can-dbc-transaction`：它既是写者的互斥标志，也可能保留整批唯一的旧副本。退出 GUI/CLI 生成器，停止该产品的构建，确认没有其他生成进程（包括其他终端和其他电脑）。无法确认时不要动事务目录。先把事务目录及受影响文件复制到输出目录以外留证；勿把它们发布或提交 Git。

| 事务目录里的状态 | 应做什么 |
| --- | --- |
| **READY** | 可能只提交了半批。先按下面的清单核对、恢复，不能只挪走标志再去编译。 |
| **COMPLETE**，没有 READY | 所有替换或所有回退已结束，只是清理未完成。不要把备份覆写回去。确认无人占用后，将残留事务目录移出输出根留证；运行产品的 DBC check。 |
| 两个标志都没有 | 可能在准备阶段中断，也可能在清理尾声中断。仅在能确认使用本版工具且标志从未被人工删除时，按上一行移出残留并 check；否则根据 Git/独立备份重新校准，不猜测磁盘状态。 |
| 同时有两标志、清单损坏、备份不全或哈希不符 | 停止构建，保留现场，从可信 Git 版本或离线备份恢复。禁止整目录覆盖产品手写文件。 |

**READY 的逐文件恢复顺序：**

1. 打开事务目录内 `plan.json`（UTF-8）。数组下标从 **0** 开始，每项 `name` 是相对输出根的生成文件路径；`old`、`new` 是 SHA-256，`null` 表示该版本中没有此文件。先检查**整份**清单：不接受绝对路径、`..`、重解析点、重复项或不是本项目生成物的名字。不要执行清单中的任何命令。
2. 对每个 `old` 非空项，以 `Get-FileHash -Algorithm SHA256 -LiteralPath <事务目录/i.old>` 核对旧备份。逐项检查当前目标：其实际字节 SHA 应等于 `old` 或 `new`，缺失计作 `null`。出现第三种内容说明可能有人手改过，停止，不覆盖。
3. 只恢复清单内的项目：`old` 非空时，按二进制将对应 `i.old` 复制回该 `name`，保留原备份；`old` 为空时，该文件原先不存在，仅在当前字节匹配 `new` 时移除，没有就保持没有。不碰手写邻居，不遍历删除目录。若失败，保留 READY，排除磁盘空间或文件占用后重核。
4. **再次逐项核实**目标哈希或缺失状态与 `old` 一致，然后才将事务目录移出输出根留证。用 `python -B tools/can_dbc_tools check <产品.json>` 确认当前配置与产物的关系。已保存新配置时，回退到旧输出后出现差异是正确的；重新生成并再次 check，退出码为 0 后再编译。

正常异常会自动回退；只有残留事务才需要上述操作。既有 Keil 工程没有自动钩子，不能以“能打开工程”代替 check。这一机制保护工具进程级错误，不提供断电后文件系统持久性保证。[设计、构建边界与测试](../../docs/07-评审与验证/通信验收/DBC-07-生成批次一致性与恢复.md)。


## P2 标准工程产物清单

仅 `hardware_profile: "standard"` 的普通 generate 同时发布 `manifest.json`，与 C/H 及辅助文件属于同一个 DBC-07 批次。三个历史产品的 C/H/Makefile 生成不变。清单包含 schema=1、generator、input_digest、channels、requires、精确 sources、include_dirs 和所有受管文件的 SHA-256；清单自身不算编译输入。input_digest 对规范化工程 JSON 与实际读取的 DBC/绑定/模型原始字节取摘要；不写本机绝对路径字段。现有 render/check 仍是产物事实来源，输入改动即便未改变 C/H 仍会使清单过期。

~~~
python -B tools/can_dbc_tools generate project/<产品>/config/can/can.json
python -B tools/can_dbc_tools manifest project/<产品>/config/can/can.json
~~~

第二条只读，为 prj 提供标准工程放行入口，调用实际 render 比对当前批次；要求配置入口固定、输出严格为产品 generated/can，输入不越出该产品，拒绝重解析路径、活动/残留事务、缺失/过期文件与清单、未列明的任意层头文件（可能遮蔽 include）。普通 check 不替代这一更严格的标准工程门槛。未登记的非生成 C 文件保留原样且不会被编译；不自动删除手写头文件，开发者需移出 generated/can 后再刷新。标准带 app_bindings 必须使用具名 signal model，旧无 model 的 comm_service 绑定仍仅保留旧产品用法。

如果由 standard 切换至 legacy，旧标准 manifest 即使留在目录中也不再是权威；prj 拒绝非 standard 工程，不按旧清单编译。普通旧产品生成不自动删除无关清单。编辑、生成、prj 刷新、Keil 构建必须串行；当前不是跨进程全局文件锁或断电原子性保证。发生事务错误按 DBC-07 恢复，不只删除标志后构建。
