# UFM 轻量级 CAN 通信与 RTE 设计

[后续计划与生成 C 验收规范](../../../tools/can_dbc_tools/ROADMAP.md) · [工具使用说明](../../../tools/can_dbc_tools/README.md)

**设计基线 · 2026-12-18 · 适用范围为经典 CAN、裸机前台调度、静态生成配置**

本文面向维护 ULP8、开发产品业务和维护生成器的工程师。第 1 节记录现状，其余章节描述目标设计和验收条件。示例接口用于评审，当前可调用接口以仓库头文件为准。

**核心约定**　DbcComm 管理报文的收发、周期和超时。RTE 保存有明确类型和读写权限的应用变量。can_dbc_tools 在 PC 上检查配置并生成两者之间的转换代码。业务工程师只需要知道变量的含义、单位、有效性和写入者。

## 1. 当前实现与下一步

| 关注点 | CVM0146 已有实现 | 目标变化 |
|---|---|---|
| RX | [dbc_rx.c](dbc_rx.c) 检查帧龄，接收成功后按报文发布 RTE，超时或停用时撤销有效性 | 保留队列边界和 UDS 路由隔离测试 |
| TX | [dbc_tx.c](dbc_tx.c) 区分 CanIf 入队、繁忙、离线和参数错误；周期状态可按最新值重试 | 暂不实现硬件发送确认 |
| 应用信号 | [应用接口](../../tasks/cvm0146_evb/generated/rte/app_signals.h) 已支持共享枚举、同帧共享状态、内部变量和精简状态 | GUI 补齐共享类型与状态编辑 |
| 映射 | [rte_comm.c](../../tasks/cvm0146_evb/generated/rte_comm.c) 同时处理两路 RX 发布和 TX 快照 | 按通道生成映射，增加一对多 TX 和显式单位换算 |
| 工具 | [EVB 工程](../../tasks/cvm0146_evb/config/cvm0146_evb.json) 已支持 CLI、GUI、应用模型和映射编辑 | 优先验证枚举改绑与工程往返保存 |

当前 EVB 工程有 17 条报文、85 个 DBC 信号、60 个应用信号。三路本地负载输出在同一轮直接交给 IO。旧 bench 和 EVB 分别输出到 `generated/` 与 `src/tasks/cvm0146_evb/generated/`。重构期间保留这两个工程作为回归基准。

**已验证的 TX 边界**　EVB 的 Pot1Permille 为 16 位，协议范围为 0～1000。写入 1200 或 70000 时，本次组帧失败且不会提交同帧其他字段。恢复合法值后可正常提交。测试覆盖手动发送与周期发送。

## 2. 模块边界

| 模块 | 管什么 | 与相邻模块如何协作 |
|---|---|---|
| CAN Driver | 中断、硬件收发、控制器状态 | 向 CanIf 提供接收帧和非阻塞发送结果 |
| CanIf | 通道、帧队列、时间戳和路由 | 向 DbcComm 分发普通帧，向 ISO-TP 分发诊断帧，接收待发送帧 |
| DbcComm | 报文匹配、收发使能、接收超时、周期和主动发送 | 调用生成的解码、超时、组帧函数，向 CanIf 提交完整帧 |
| dbc_canX | 每条报文的配置、编解码入口 | 调用 cantools 生成的 pack/unpack 和对应的 rte_canX 函数 |
| rte_canX | DBC 字段与应用信号的语义转换 | 做枚举、单位、范围、无效编码转换，调用类型明确的 RTE 接口 |
| RTE | 应用变量、默认值、读写权限、可选有效性 | 为 CAN、IO、诊断及业务模块提供同一套应用接口 |
| Application | 负载决策、请求仲裁、故障策略 | 读请求、写结果，通过设备接口操作硬件 |

**依赖方向**　业务只包含 RTE 公共头和必要的设备接口。DbcComm 核心不包含车型、RTE、cantools 或 MCU 寄存器头文件。项目配置在初始化时连接通道、回调和 CanIf。CanIf 不解析应用信号。ISO-TP 与 DbcComm 共用 CanIf，诊断帧无需经过 DbcComm。

## 3. 从 CAN 到应用

~~~mermaid
sequenceDiagram
    participant IF as CanIf
    participant COM as DbcComm RX
    participant B as dbc_canX
    participant M as rte_canX
    participant R as RTE
    participant A as 业务任务
    IF->>COM: 通道、帧、接收时间
    COM->>COM: 检查使能、ID、IDE、RTR、DLC 和帧龄
    COM->>B: 调用该报文的 unpack
    B->>B: cantools 解码到局部结构体
    B->>M: 转换并校验全部映射字段
    alt 报文可接受
        M->>R: 发布应用值与有效性
        B-->>COM: 成功
        COM->>COM: 保存有效帧的接收时间
    else 整帧被拒绝
        B-->>COM: 失败，保留旧值及原计时
    end
    opt 有效报文进入超时
        COM->>M: 仅在状态切换时通知一次
        M->>R: 标记相关输入失效
    end
    A->>R: 读取请求和有效性
~~~

### 接收规则

1. 每个逻辑通道一个实例。按通道、ID 和 IDE 确定身份。初期使用一次线性查找，当前工具继续禁止同通道重复数值 ID。
2. 在硬件接收或中断入队时记录单调毫秒时间。排队期间已过期的控制帧不得恢复请求。时间比较用无符号差值，约定允许的最大间隔，测试计时回绕。
3. 先解码到局部变量，完成可能拒绝整帧的检查，再发布应用变量。单线程前台中，发布过程不调用业务任务，不允许重入。
4. 区分通信超时与业务枚举 INVALID。合法收到 INVALID 可以刷新报文时间。某个字段为保留值时，按项目约定映射到无效枚举或标记该字段失效。只有明确要求整帧拒绝时才影响其他字段。
5. 上电或重新启用 RX 后输入无效，等待第一条有效帧。有效帧超时后只通知一次，下一条有效帧恢复。关闭 RX 时撤销相关有效性，重新启用时 CanIf 只为该 DBC 路由记录接收队列边界，拒绝此前已经入队的帧。同一通道的 UDS 仍按原路由接收，不清整个队列。边界以入队为准，不比较毫秒时间，也不清控制器硬件邮箱。超时配置为 0 表示关闭超时监控。
6. 普通信号只保存最新值。短脉冲及要求逐次消费的命令需要业务明确锁存或排队，不能假定轮询变量会观察到每一次变化。

## 4. 从应用到 CAN

~~~mermaid
sequenceDiagram
    participant A as 业务任务
    participant R as RTE
    participant C as DbcComm TX
    participant B as dbc_canX
    participant M as rte_canX
    participant IF as CanIf
    A->>R: 写入当前状态和电流
    C->>B: 周期到达或收到主动请求
    B->>M: 准备本次报文
    M->>R: 读取本帧所需信号
    M-->>B: 返回完整快照或错误
    alt 快照有效且编码成功
        B-->>C: 返回完整 CAN 帧
        C->>IF: 提交帧
        IF-->>C: 已接受、繁忙、离线或参数错误
    else 任一必需字段失败
        B-->>C: 放弃本次发送并记录原因
    end
~~~

- 业务写 RTE 仅更新本地值。发送到期才读取快照。当前单线程模型要求快照读取期间无其他写入者，中断只负责入队。
- 同一帧的值、有效性、计数器一起准备。按顺序检查应用值、单位换算结果、协议范围、编码后的位宽和 pack 返回长度。浮点转换前检查非有限值。禁止靠强转、截断或掩码修正非法输入。
- 必需字段失败时默认取消本次发送。若协议规定替代值或无效编码，明确配置后才允许上报。不能把初始化的零当作有效传感器读数。
- 周期为 0 表示只接受主动请求。首次使能后在下一调度拍发送，逐报文首次偏移列入 P1.2。错过多个周期时，状态报文只发最新快照一次并保持周期相位。
- 周期状态报文重复到期只保留最新值。CanIf 繁忙后至少等待 10 个调度 tick 再尝试，离线后等待 50 个 tick（EVB 分别为 10 ms、50 ms）；不补发错过的周期。CanIf 只替换还在软件队列中的同通道、同 ID/IDE/RTR 周期状态。主动发送、ISO-TP 和已交给驱动的帧不参与替换。
- CanIf 接受请求只表示已接管帧数据。硬件发送确认、事务队列和 E2E 计数器提交时机按后续产品需求另行设计。

## 5. 裸机调度与存储

[EVB 主循环](../../tasks/cvm0146_evb/cvm0146_evb.c) 已拆开 CanIf 收发，先按实际经过时间推进已有 RX 计时，再分发带帧龄的队列数据。应用在两者完成后读取接收快照。旧的一毫秒入口仍可用于原有工程。

~~~text
CAN RX 中断  →  记录时间并入队

前台循环
  1. 更新系统时间，推进已有报文的超时计时
  2. 分发 CanIf 接收队列，刷新 RTE 接收快照及有效性
  3. 按各自周期运行采集、业务和设备控制
  4. 处理 DbcComm 周期及主动发送请求
  5. 提交 CanIf 待发送队列
  6. 运行其他任务并按现有策略喂狗
~~~

调整时保留 ISO-TP、UDS、NVM 的调度契约。RTE 不建任务、不做全信号扫描、不动态分配内存。回调只做有限的转换和数据更新，禁止递归调度、阻塞等待和在 ISR 中执行应用逻辑。

| 对象 | 存储与所有者 | 最少需要的数据 |
|---|---|---|
| RX 配置 | Flash，生成的 static const 表 | ID、IDE、DLC、超时时间、解码与超时回调 |
| TX 配置 | Flash，生成的 static const 表 | ID、IDE、DLC、周期、偏移、组帧回调 |
| RX 运行状态 | RAM，dbc_rx | 最后有效接收时间、等待/有效/超时状态 |
| TX 运行状态 | RAM，dbc_tx | 下次发送时间、待发标志 |
| 应用变量 | RAM，rte_signals | 明确类型的值，按需增加有效性、更新计数或时间 |
| 帧与临时快照 | CanIf 队列及当前调用栈 | 回调不能保留临时指针，CanIf 接受时复制完整帧 |

## 6. 代码放在哪里

EVB 当前布局如下。产品选择生成目录，Bench 示例继续留在 src/mid/dbc/generated/。

~~~text
src/mid/dbc/
    dbc_comm.h          公共类型和接口
    dbc_internal.h      跨文件的内部声明
    dbc_comm.c          初始化、实例和通道控制
    dbc_rx.c            报文匹配、接收和超时
    dbc_tx.c            调度、快照和发送
src/tasks/cvm0146_evb/
    config/             两份矩阵、工程、信号模型和映射
    generated/
        dbc_bindings.c/.h       通道实例入口
        dbc_binding_canX.c/.h   单通道回调、配置表和运行数组
        dbc_generated_canX.c/.h 编解码
        comm_signals.c/.h       通信信号目录
        rte_comm.c/.h           应用和报文之间的转换
        rte/                    应用信号和内部声明
~~~

X 表示实际通道号。初期不为查找、超时、周期偏移分别建立模块。保留必要的报文级回调，信号级转换生成直接的 C 函数调用。

## 7. 工具与生成代码约定

[工程文件](../../tasks/cvm0146_evb/config/cvm0146_evb.json) 定义通道、节点、报文方向、周期和超时。[应用模型](../../tasks/cvm0146_evb/config/cvm0146_evb_signals.json) 定义业务类型、单位、默认值和访问方式。[绑定文件](../../tasks/cvm0146_evb/config/cvm0146_evb_bindings.json) 连接二者。共享类型已支持。独立应用单位换算和一对多发送列入 P1.1，当前工具的实际字段见[工具说明](../../../tools/can_dbc_tools/README.md)。

### 生成器检查

- GUI 和 CLI 共用同一份模型、校验器和模板。预览、生成、check 的结果保持一致。
- 检查名称和 C 标识符冲突、重复 ID、保留诊断 ID、方向、DLC、位域、周期、超时和默认值。当前只支持经典 CAN，不引入 CAN FD。
- 每个应用信号有一个明确写入者。允许多个消费者。多个来源需要独立输入和业务仲裁。内部信号无需 DBC。
- 检查共享类型、单位、比例、枚举映射完整性和数值可表示范围。RX 可将多个原始码合并到一个应用枚举，TX 必须为每个可发送枚举指定唯一编码。
- 错误信息定位到通道、报文、字段和应用信号。只覆盖工具拥有的生成文件。保持输出顺序稳定，方便逐行审查差异。

### C 代码阅读规范

生成代码允许重复。工程师应能沿着变量名逐行找到读取、检查、转换、赋值和提交位置，在 Keil 直接打断点。具体样例、检查表和驱动修改边界见[工具实施计划](../../../tools/can_dbc_tools/ROADMAP.md)。

使用 C99、固定宽度整数、明确的局部变量和带大括号的控制结构。函数与变量使用小写下划线，类型以 `_t` 结尾，枚举常量用大写。文件内函数和变量使用 `static`。配置表使用指定成员初始化。每个通道按 RX 函数、TX 函数、配置表、运行数组、实例的顺序组织。

每条报文标注名称、通道、ID、帧格式、DLC、周期或超时。每个需要换算的字段写明源单位、目标单位。允许重复的直接赋值。避免信号级函数指针链、通用 void 指针和运行时字符串查找。

以下示例展示生成风格。假设客户将原始码 2 定义为保留值，EVB 的 Load0Request 实际将 2 定义为 BLINK，不能照搬该映射。

~~~c
static load_request_t decode_load_request(uint8_t raw)
{
    switch (raw)
    {
    case 0:
        return LOAD_REQ_OFF;
    case 1:
        return LOAD_REQ_ON;
    default:
        return LOAD_REQ_INVALID;
    }
}

void rte_can0_rx_load_command(const load_command_t *msg)
{
    load_request_t request;

    request = decode_load_request(msg->load0_request);
    rte_update_load0_request(request);

    request = decode_load_request(msg->load1_request);
    rte_update_load1_request(request);
}
~~~

应用只读的输入由内部接口更新。普通内部变量可以直接返回值，需要有效性的信号使用 bool 返回有效性并通过指针输出值。接口形式由应用模型决定，换通道或 DBC 时保持稳定。

## 8. 用 HSD 负载检查分层

| 步骤 | 负责模块 | 行为 |
|---|---|---|
| 收到开关请求 | DbcComm、rte_canX | 解码并更新 Load0Request |
| 判断是否允许开启 | 应用 | 结合请求、授权和故障状态写 Load0Enable |
| 驱动并持续采样 | HSD 设备与控制模块 | 控制 IN，采集 CS，换算电流，执行负载保护 |
| 发布结果 | 应用 | 分别写 Load0Status 和 Load0CurrentMa |
| 到达各自周期 | DbcComm、rte_canX | 状态帧和电流帧分别取值并发送 |
| 请求失效 | DbcComm、RTE、应用 | 通知失效，应用依据负载策略决定关闭、保持或降级 |

故障关断不等待通信周期。保护阈值、浪涌时间、锁存和恢复条件由器件及负载要求决定。EVB 只用 LED 验证逻辑输出，电位器和电池通道验证 ADC 遥测，电流有效性为 NoSensor。

## 9. 迁移与验收

截至 `bcc25c2`，阶段 1～3 的基线和关键边界测试已落地。阶段 4 已有独立 `src/tasks/cvm0146_evb/generated/rte/`、共享类型和报文驱动的 RX。EVB 产品目录已迁移，分通道映射仍在计划中。阶段 5 已完成 EVB、替换矩阵、S2 与红色 PWM 试点，真实车型矩阵的性能和资源评估待做。以下阶段号记录框架迁移，工具迭代按 [P0～P2 计划](../../../tools/can_dbc_tools/ROADMAP.md) 执行。

| 阶段 | 改动 | 验收条件 |
|---|---|---|
| 1 | 固化旧 bench、EVB 和边界测试 | 新旧配置可复现，记录 Keil Flash、RAM 和收发基线 |
| 2 | 拆分 DbcComm RX/TX，增加整帧准备与失败返回 | 1200‰ 被拒绝，70000 与同帧有效字段不会产生部分提交，合法数据可恢复发送 |
| 3 | CanIf 加入接收时间、分离收发调度 | 覆盖队列延迟、计时回绕、通道停用重启、队列满和错过周期 |
| 4 | 生成共享类型、直接映射和独立 RTE | 业务可脱离 CAN 编译，未映射内部变量可使用，无全量轮询依赖 |
| 5 | Keil 和台架回归，再评估真实通信矩阵 | 对比资源占用、执行时间、总线周期和错误统计，确认业务语义不变 |

PC 回归从仓库根目录执行。

~~~powershell
python tools/can_dbc_tools check
python tools/can_dbc_tools check src/tasks/cvm0146_evb/config/cvm0146_evb.json
Push-Location tools/can_dbc_tools
python -m unittest discover -s tests
Pop-Location
~~~

实板使用 [RTE 回归脚本](../../../scripts/check_cvm0146_rte.py)。Kvaser CH1 接 CAN0、CH2 接 CAN1，500 kbit/s，串口 COM4。按现有台架约定只做正常通信和停止发送后的超时检查。CAN0 请求超时 200 ms，CAN1 授权心跳超时 600 ms。总线观测到的首条关闭状态还包含状态帧发送周期和采集延迟。队列满、通道不可用等异常优先在 PC 模拟。

**暂缓实现**　完整 E2E、硬件发送确认事务、多级通信生命周期、事件队列、报文组和复杂混合调度。出现明确产品需求时再增加。移除旧缓存或接口前先确认 Shell、诊断及旧工程的调用方已迁移。

### S2 单路灯光试点

只改 EVB 的红灯。现有板级 GPIO 返回逻辑按键值，业务模块对按下/松开各做 20 ms 消抖。稳定按下优先点亮红灯；松开后按现有 CAN 授权、有效性和请求决定，缺失或失效就关闭。绿灯、蓝灯和 CAN 报文布局不变。红灯状态由逻辑 GPIO 回读后上报，CAN1 的 ButtonS2Pressed 报告消抖后的 S2。此规则用于开发板闭环，不等同于真实车灯的负载保护或量产仲裁。

PC 测试覆盖抖动、19/20 ms 边界、计时回绕、授权/失效及无 CAN 的本地控制。板测先在不操作 S2 的情况下运行正常 CAN 回归，再用 S2 台架脚本在 CAN 持续请求 OFF 时记录松开、按下、松开，以及红灯 GPIO 和 CAN 反馈。

### RGB 红色通道调光试点

RGB 红色 PWM 与 S2 试点的单色红灯是不同的输出。按住 S3（20 ms 消抖）时由 POT1 控制亮度，松开后由已授权并仍有效的 CAN0 EvbRgbCmd Manual 控制；OFF、无效、超时或未支持的 Breath 均关闭。不允许沿用失效的 ADC 读数。EVB 使用 1 kHz PWM 和整数百分比，CAN1 EvbLedStatus 回报驱动接受的红色占空比；实板波形另用 RGB sample 验证。绿蓝 PWM 不加入本轮控制；EVB RTE 配置下 Shell 只读取 RGB 状态和波形，不能绕开调光业务写 PWM。
