# CVM0146 内部看门狗驱动设计

<a id="1-它在哪管什么"></a>

## 1. 定位与边界

每次启动，系统确认当前产品要求的内部看门狗配置；业务跑完一轮才给驱动服务机会。**请求刷新、写入刷新命令、得到外部保护效果**不是同一件事。

```text
产品 main → sys_init → wdg_init    → 产品所需模式 → SDK 配置及读回
         → sys_feed → wdg_service → 内部到期写   → SDK Refresh
                                   → 板 service 钩子（随后，每轮）
```

| 所在层 | 本层拥有 | 明确不做 |
|---|---|---|
| 系统入口 | 依 `wdg_init` 的结果决定是否进入 ready | 不解锁寄存器 |
| CVM0146 WDG 驱动 | 定义所需模式、软件期限和周期写计数 | 不代替任务健康监督 |
| 厂商驱动 | 在短写窗完成配置并核对实际模式 | 不决定业务是否可以继续 |
| 板级钩子 | 提供独立的外部监控初始化/服务入口 | 当前弱实现不控制外部器件 |

<a id="2-一次完整走查4000-ms-配置从启动到首次刷新"></a>

## 2. 一次完整走查：4000 ms 配置到首次刷新

选内部 WDG 尚未开启且可更新的启动路径。EVB / TurnLamp 的配置间隔为 4000 ms；以下时间是便于对照调度的相对时间。

1. `sys_init()` 完成 SDK 实例绑定、时基及早期外设初始化后调用 `wdg_init()`。
2. 驱动设 LPO 128 kHz、256 分频，即 500 计数/s。4000 ms 对应 2000 计数；软件刷新间隔取四分之一，即 1000 ms。
3. `WdgDrv_ConfigureChecked()` 核实设备可配置，在短临界区写 CNT/CS/TOVAL，恢复进入前的 PRIMASK。同步并读回所需普通模式后，返回 `WDGDRV_CONFIGURED`。
4. 以设期限时为 **0 ms**：`wdg_init()` 保存 1000 ms 到期标记，执行板级初始化钩子并返回 true。`sys_init()` 随即执行 `__sys_ready()`。
5. 在 **999 ms** 的前台轮尾，`sys_feed()` 调用 `wdg_service()`；内部期限尚余 1 ms，本轮只运行板级 service。
6. 下一次前台轮尾是 **1200 ms**。内部驱动刷新一次，周期写计数加 1，从本轮重新安排下一次约 **2200 ms**；随后调用板级 service。

| 本次前台时刻 | 内狗动作 | 板级动作 |
|---:|---|---|
| 0 ms | 安排约 1000 ms 到期 | 初始化钩子一次 |
| 999 ms | 继续等待 | service 一次 |
| 1200 ms | 写一次，安排约 2200 ms 到期 | service 一次 |

<a id="3-状态机"></a>

<a id="31-启动门禁sys_init--ready"></a>

## 3. 状态机：启动能否放行，前台是否到期

```text
wdg_init
  ├─ CONFIG_IWDG_INTERVAL=0  → cvm_external_wdg_init → true
  └─ 要求内部 WDG → start_required_internal_wdg → WdgDrv_ConfigureChecked
       ├─ 已运行，普通配置吻合  → WDGDRV_INHERITED  ─┐
       ├─ 新写，读回吻合        → WDGDRV_CONFIGURED ─┴→ 设期限 → 板 init → true
       └─ 其他结果（F1/F2）     → false → sys_init 停止
```

<a id="32-sdk-configurechecked-决策"></a>

**Checked 的两条路径。** 已运行且配置接受、同步完成、普通模式吻合时，只读接管，保留剩余计数。未启动且可更新时，先备好寄存器值；保存 PRIMASK，短暂屏蔽中断，解锁 CNT、写 CS/TOVAL，再恢复 PRIMASK。首次配置等 RCS，同步等 CSD，再读回。写后失败见 F2。

读回比较 EN、时钟、分频、窗口使能、TOVAL、INTR、DEBUG、STOP、UPDATE 和 TEST。TEST 的 0/1 都属普通计数；关闭窗口时忽略 WIN 阈值。不将历史 W1C 标志作为配置不符，本器件没有独立 WAIT 位。

<a id="33-一轮前台服务"></a>

```text
wdg_service
  │
  ├─ service_internal_wdg（配置要求内狗时）
  │    ├─ 未就绪 / 测试已停更 / 仍有余时 → 返回给 wdg_service
  │    └─ 到期 → WdgDrv_Refresh → 写计数加一 → 从本次重新计时
  │
  └─ cvm_external_wdg_service（每轮，默认空实现）
```

<a id="4-配置与字段"></a>

## 4. 接口与数据：谁写状态，谁能用它判断

| 调用者 | 直接调用 | 含义 |
|---|---|---|
| `sys_init` | `wdg_init` | true 后才执行 `__sys_ready` |
| `wdg_init` | `start_required_internal_wdg` | 必需内部 WDG 的启动检查 |
| `start_required_internal_wdg` | `WdgDrv_ConfigureChecked` | 传实例、模式和每次等待读次数上限 |
| `sys_feed` | `wdg_service` | 每轮业务末尾给一次服务机会 |
| `service_internal_wdg` | `WdgDrv_Refresh` | 到期写一次，不返回物理确认 |

| 字段 | 谁写 → 谁读 | 单位 / 含义 | 寿命 |
|---|---|---|---|
| `CONFIG_IWDG_INTERVAL` | 产品配置 → 驱动构建 | ms；0 表示不管理，非零范围 10–131070 | 此构建 |
| `wdg_start_state` | `wdg_init` → 驱动／调试器 | 启动结果枚举 | 本次启动 RAM |
| `refresh_deadline_ms` | 初始化/周期刷新 → 内部服务 | `time_get` 的到期标记，不是 raw tick | 至下次安排 |
| `periodic_refresh_writes` | 内部周期刷新 → Shell/调试器 | 周期写次数，排除 Shell 测试末次写 | 本次启动 RAM |
| `periodic_refresh_inhibited` | Shell 测试 → 内部服务 | 停止周期刷新标志 | 本次启动 RAM |
| `WDG_STATUS_READ_LIMIT` | 驱动常量 → SDK 等待函数 | 每次等待最多 4,000,000 次寄存器读取 | 此构建 |

当前普通模式选择 EN=1、WIN=0、INTR=0、DEBUG=0、STOP=0、UPDATE=1。超时计数按 2 ms/计数向上取整。产品配置为 0 时不管理内部狗，并不代表硬件已经关闭。

<a id="5-失败语义与边界"></a>

## 5. 失败语义与反例

| 编号 | 触发条件 | 调用实际做了什么 | 对系统意味着什么 |
|---|---|---|---|
| F1 | 原模式不符或写前同步超时 | 本调用尚未写新配置，返回具体原因 | 停在 ready 前；已继承的内狗可能继续计数 |
| F2 | 新写后等待超时或配置读回不符 | 配置写已经发生，结果未证实 | 停在 ready 前，不能承诺寄存器已回滚 |
| F3 | 上电继承的配置吻合 | 只读接管，不重置计数 | 不能由吻合推算距离首次硬件复位还剩多少时间 |
| F4 | 启用的 Shell 停喂测试 | 单独再写一次，阻止后续内部周期写 | 不直接触发复位，板级 service 仍运行 |

启动失败原因可在本次启动 RAM 的 `wdg_start_state` 读取，不靠 Console。GPIO/LED 等可能已初始化；不进入业务不等于引脚清零、负载安全或硬件已停止。解锁写窗用总线周期描述，同步等待用 WDG 时钟描述；有限次寄存器读取不是实测微秒数。

## 6. 证据边界

| 层次 | 已有证据 / 待取证项 | 不能据此宣布通过 |
|---|---|---|
| 已实现 | 系统门禁、读回、周期写及板钩子均有明确入口 | 正常刷新代表全部任务健康 |
| Host | 实际 C 入口的正常/拒绝/超时、PRIMASK 恢复、Shell 最后一次写均有独立断言 | 真芯片的同步时间 |
| 目标构建 | EVB 与 TurnLamp 的实际编译及 MAP 覆盖了 Checked 入口 | 真实总线写窗或首次刷新余量 |
| 待实物 | 真 POR 寄存器、初始计数、首次实际刷新、停喂复位及输出状态 | |

## 7. 设计目标与未实现

外部 GPIO 翻转、SPI 窗口/问答喂狗及任务健康监督均为另一设计；本页两个弱钩子不是外部芯片已实现的证据。若产品需要这些功能，先确定板卡型号、时序窗口、输出接管和可验证的失败动作。

### 附录 A · 术语

**POR**：上电复位。**RCS/CSD**：硬件用于标识首次配置/配置同步的状态。**写窗**：解锁至写配置允许的总线时钟范围，与软件刷新间隔无关。

### 附录 C · 精确索引与证据

| 问题 | 可复核的入口 |
|---|---|
| 顶层、周期、结果枚举 | [系统入口](../../../src/lib/sys/sys_cvm0146.c)，37–67 行；[公开头](../../../src/include/ulp/wdg.h)；[驱动](../../../src/drivers/wdg/wdg_cvm0146.c)，30–110 行 |
| Checked 接口和写窗 | [SDK 枚举](../../../src/cpu/cvm0146/sdk/drivers/wdg/wdg_drv.h)，90–103 行；[SDK 实现](../../../src/cpu/cvm0146/sdk/drivers/wdg/wdg_drv.c)。解锁写窗 128 个总线钟；同步约 7–8 个 WDG 钟。旧 void Configure 不自动获得 Checked 的有界性 |
| 手册冲突与上板前提 | CVA-CVM014x-RM-001 V2.5 第 215–217 页：文字描述复位关闭，表 22-3 为 CS=0x000102A0，EN=1/RCS=0/CSD=1/UPDATE=1；不能由两种描述猜测实板起始状态 |
| 验证记录 | [2.3 专项](../../07-评审与验证/low-level-remediation.md#wdg-startup-23)；[Host 用例入口](../../../scripts/tests/test_wdg_startup.py) |
| 跨模块与维护 | [系统健康监督](../../02-系统设计/UFM基础运行环境设计.md#7-看门狗和健康监督)；[前台顺序](../基础与运行/runtime.md)；[厂商补丁台账](../../../src/cpu/cvm0146/SDK_PATCHES.md)；[编码规范](../../04-工程规范/coding.md) |
