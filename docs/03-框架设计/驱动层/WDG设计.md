# CVM0146 内部看门狗驱动设计

**用途：** 解释当前 CVM0146 产品如何确认内部看门狗、何时可以进入业务、谁负责实际刷新。它不是通用 WdgM，也不是外部芯片方案。系统策略见[基础运行环境](../../02-系统设计/UFM基础运行环境设计.md#7-看门狗和健康监督)；旧框架背景见[运行机制](../基础与运行/runtime.md)，各批次测试及未验项见[2.3 整改记录](../../07-评审与验证/low-level-remediation.md#wdg-startup-23)。

## 1. 调用者及边界

| 所在层 | 本层拥有 | 明确不做 |
|---|---|---|
| [系统入口](../../../src/lib/sys/sys_cvm0146.c) | 在 sys_init 中调用一次 wdg_init；false 时停止，不执行 __sys_ready。保留应用原有前台 sys_feed 入口。 | 不写芯片寄存器，不根据日志或请求次数宣布设备正常。 |
| [UFM 驱动](../../../src/drivers/wdg/wdg_cvm0146.c) / [公开头](../../../src/include/ulp/wdg.h) | 构造产品所需正常运行 profile；解释 SDK 结果；维护下次刷新期限、软件写计数和 Shell 测试禁止位；按契约调板级钩子。 | 不接触 WDG 寄存器或解锁键，不替外部芯片决定喂狗窗口，不从 ISR 喂狗。 |
| [CVA SDK WDG](../../../src/cpu/cvm0146/sdk/drivers/wdg/wdg_drv.h) | WdgDrv_Init 绑定，GetDefaultConfig 初始化配置；本地增补 ConfigureChecked 负责有界配置、读回和分类；Refresh 写刷新命令。 | 不知道业务是否健康、产品是否上电控制、多久喂一次；不日志、不代为反复重试或发起软件复位。 |

```text
sys_init -> wdg_init -> 配置不要求(0) --------------------> 板级初始化 -> ready
                        已配置/只读继承 ------------------> 板级初始化 -> ready
                        必需配置未确认 -> false -> sys_init 停止，无业务

已完成的一轮前台 -> sys_feed -> wdg_service
                                 +-> 内狗已确认、未被测试禁止、已到期：SDK Refresh
                                 +-> 板级 service 钩子：每轮提供机会，按板自己的窗口执行
```

### 分层图：谁发请求，谁决定放行业务

```mermaid
flowchart TD
  APP["产品 main / 每轮前台"] --> SYS["系统入口：sys_init / sys_feed"]
  SYS --> PORT["ulp/wdg.h：wdg_init / wdg_service"]
  PORT --> DRV["CVM0146 产品驱动：确定模式、到期和喂狗资格"]
  DRV --> SDK["厂商 WDG：ConfigureChecked / GetCurrentConfig / Refresh"]
  SDK --> REG["MCU 内部 WDG 寄存器及独立计数时钟"]
  DRV --> HOOK["当前可选板级钩子；默认空实现"]
  HOOK -. "仅未来明确选型后" .-> EXT["板级 GPIO 或 SPI 外部监控器"]
```

| 调用 | 输入与单位 | 调用约束 | 调用者如何解释结果 |
|---|---|---|---|
| `bool wdg_init(void)` | 沿用本产品编译配置，无运行时参数 | CVM0146 系统初始化一次；先有平台时钟、时基与已绑定的 SDK 实例 | true：内部要求满足或不接管，且完成外部初始化钩子。false：不可进入正常控制；不承诺内狗已关闭。 |
| `void wdg_service(void)` | 无参数；使用内部保存的到期时刻 | 仅启动成功后，从已完成的前台轮调用，不在 ISR 中喂 | 不返回硬件应答；板级 service 每轮获一次机会。 |
| `WdgDrv_ConfigureChecked(obj, config, maxReads)` | 已绑定实例、普通模式配置；maxReads 是**每次等待**的读取次数 | 配置单一所有者；所选时钟已稳定；预算大于零 | CONFIGURED / INHERITED 才是正常结果；其余带原因。写后失败不能视为无写入或回滚。 |
| `WdgDrv_Refresh(obj)` | 实例，无时间参数 | 仅在上层判定需要时调用；硬件无该软件写的独立成功确认 | 不产生业务健康判定。 |

**产品代码怎么用？** EVB/TurnLamp 原有 main 仍走系统接口，不在 APP 新增第二个喂狗点。以下为简化调用，不是额外调度器：

```c
sys_init();                 /* Fails closed before application control if required. */
for (;;) {
    /* Run this product's existing foreground tasks. */
    sys_feed();             /* Service opportunity, not an unconditional refresh. */
}
```

## 2. 配置与状态

- CONFIG_IWDG_INTERVAL 单位为 ms。**0** 只表示产品不接管内部硬件，不能推出它物理关闭。正值 **10～131070 ms**；负值或越界值编译拒绝。驱动显式选择 LPO 128 kHz、256 分频，所以一个标称计数 2 ms，timeout counts 向上取整。非窗口、不开看门狗中断和调试/停止计数，不请求测试模式；未实现的模式向 checked 接口请求会被拒绝。
- SDK 检查已初始化的实例、可表示的配置和正轮询预算。不支持的请求不写硬件；已运行的设备必须已接受配置、同步完成、模式完全匹配并处于正常计数。相符只读接管，不改计数；不符拒绝。成功不意味着 LPO 在振荡，也不意味着剩余计数足够完成剩余初始化。
- 未启动的设备仅在允许更新时配置。细节见 [SDK 实现](../../../src/cpu/cvm0146/sdk/drivers/wdg/wdg_drv.c)：

```text
确认前一配置同步 / 已锁定
  ├─ EN=1：只比对当前配置 -> INHERITED 或拒绝，没有刷新写
  └─ EN=0 且可更新：在RAM备好值
        ↓ 保存PRIMASK -> 屏蔽中断 -> CNT解锁、CS、TOVAL -> 还原进入前PRIMASK
        ↓ 首次配置才等RCS；等CSD；再次读回实际配置
      CONFIGURED 或返回分阶段失败；写后失败不是回滚
```

128 个总线钟是解锁写窗，7～8 个 WDG 钟是同步，不应把同步等待留在新建的屏蔽区。单次轮询上限为 400 万次寄存器读取，不是实测毫秒。RCS 不是任意一次更新的应答。比较 EN、时钟、分频、窗口使能、TOVAL、INTR、DEBUG、STOP、UPDATE 和 TEST 正常计数；TEST 的 0、1 同属正常，忽略已关闭的 WIN 阈值及历史 W1C 标志。本家族无独立 WAIT 位。

### 配置取值与初始化分支

| 当前产品事实 | 取值/单位 | 对行为的影响 |
|---|---:|---|
| 内狗间隔（唯一产品输入） | 0 或 10～131070 ms | 0 不访问内部 WDG；其余非法值在编译时拒绝，不回退为零。 |
| 时钟 / 预分频 | LPO 128 kHz / 256 | 名义 500 计数/s；4000 ms → 2000 计数。 |
| 被配置的普通模式 | EN=1，WIN=0，INTR=0，DEBUG=0，STOP=0，UPDATE=1 | 不做窗口值更新，不切入字节测试模式。 |
| 软件刷新周期 | 配置间隔 / 4，整数 ms | 4000 ms → 1000 ms；time_get 产生的是到期标记，不是 raw tick。 |
| 每次状态等待上限 | 4000000 次 CS 读取 | 不依赖 SysTick；不是物理超时承诺。寄存器识别与芯片实际时钟活性须分开验证。 |

```mermaid
stateDiagram-v2
    [*] --> Requirement
    Requirement --> BoardInit: interval = 0，内狗不接管
    Requirement --> Inspect: interval 有效且非零
    Inspect --> Stopped: 请求无效、预同步超限或现态不允许
    Inspect --> VerifyExisting: 设备已使能
    VerifyExisting --> BoardInit: 已接受且模式一致，零写
    VerifyExisting --> Stopped: 继承配置不一致
    Inspect --> Program: 设备未使能且可写
    Program --> Confirm: 写完并恢复原 PRIMASK
    Confirm --> BoardInit: 首配及同步和模式确认
    Confirm --> Stopped: 同步或读回失败，不盲重试
    BoardInit --> Ready: 初始化钩子返回
    Stopped --> [*]: 由 sys_init 停止正常业务
```

**写前和写后失败要分开看。** 写前请求被拒、不允许写或既有配置不匹配，本调用没有改芯片。已经写入后 RCS 超时、CSD 超时或读回不符，报告的是“未证实所需保护”，不是“已恢复原值”。两种失败的系统决策同样是不放行，但板测取证顺序不同。调试器可查本次 RAM 状态 `wdg_start_state`；它不是跨复位日志。对应枚举及含义见 [wdg_drv.h](../../../src/cpu/cvm0146/sdk/drivers/wdg/wdg_drv.h)。

## 3. 喂狗、观测与后续硬件

默认 EVB 与 TurnLamp 用 4000 ms 配置、前台约每 1000 ms 获得一次内部写机会。到期后用**本次**时间安排下一次，不因错过几轮追补；每轮都调用 sys_feed 不等于任务都健康。软件统计仅为周期刷新写次数，无芯片 ACK。Shell 的 WDG test 单独再写一次，然后阻止后续内部周期刷新；它不直接触发复位、不停止外部钩子。

失败原因保存在本次启动 RAM，调试器可查；无 Console 也不会放行业务。失败停机不是清零所有引脚的安全承诺：GPIO/LED/可选 Console 可能已初始化，继承的狗可能仍在计数。缺少产品签认时不强制复位、不写 NVM。若将来选外部 GPIO 翻转或 SPI 窗口/问答器件，由具体芯片驱动和实际板定义窗口、总线错误与超时后的硬件接管；当前默认两个弱钩子为空，未实现外部硬件或任务健康监督。

**待实物确认：** 手册 V2.5 §22.2.3.3 的“复位关闭”和表22-3 的 CS=0x000102A0 (EN=1/RCS=0) 不一致，不能推断某板能冷启。以隔离台架真 POR、首次访问前寄存器、计数与首次刷新余量以及停喂后的复位/输出为验收对象。现有 Host 模型、两目标构建和 MAP 不替代这一步。

**维护：** 用户批准仅对原 SDK 的 wdg_drv.c/.h 增补可核验正常模式入口；保留原版权和旧 API。尤其旧 void Configure 仍可能无界等待，不能因新增入口而声称整个 SDK 都有超时。升级厂商包时核对两处差异，按 [编码规范](../../04-工程规范/coding.md) 审查并复跑成功、拒绝、写前/后失败、旧 ABI 和产品构建，再更新本页与验证记录。


## 4. 一轮前台如何服务：以 4000 ms 为例

```text
时刻(ms)   内部计数写                    外部service（若板有实现）
    0      启动确认，设下次约在 1000      板初始化一次
  999      未到期，没有写                本次前台仍服务一次
 1200      这一轮到期，只写一次          本次前台仍服务一次
           下一轮最早约在 2200；不补发中间错过的次数
 Shell     单独写一次后禁止周期刷新       不触碰外部看门狗的窗口
```

| 设计验收问题 | Host / 构建可以检查什么 | 哪些不能据此宣布通过 |
|---|---|---|
| 旧/新配置是否被误认为正常 | 真实 sys_init 分支、SDK 配置无写继承、模式不符、写后失效、回读确认、板钩子是否被调用 | 真实 POR 的 CS 值、实际时钟频差 |
| 限次是否有效且恢复中断状态 | 延迟及不出现的模拟状态、初始 PRIMASK=0/1、两个实际目标的写窗与调用符号 | 芯片上最坏 ISR 延迟或已验证128个总线周期余量 |
| 运行中是否有按期保护 | 过期与未到期、Shell停内部刷新而板钩子仍继续、软件计数口径 | 真板首喂余量、停止刷新后真实复位及负载安全 |
| 旧接口及构建是否保留 | 普通/窗口/已启动时旧 Configure 的既有行为、正式两产品源与分组唯一 | 其他芯片/其他厂商接口具有相同保护或量产放行 |
