# UFM 工程与 CAN 通信配置工具协同设计

**V0.1 | 2026-12-30 | binbina | 设计评审稿，未实施**

适用对象：今后由 tools/prj 创建的 CVM0146 标准工程；Keil UV5/AC6，Classic CAN，裸机默认；保留独立、Bootloader、APP 三种角色。本文补充 [PRJ-00 工程生成器与产品目录设计](../../06-开发与交付/配置工具预研/PRJ-00-工程生成器与产品目录设计.md)，不改变历史产品的构建方式，不涉及本轮 Bootloader 刷写试验。当前实现以源码为准，设计目标不等于验收结果。

## 1. 定位与总览

**prj 管工程、平台与模块选择；can_dbc_tools 管通信矩阵、通信参数、信号绑定及其 C 产物。** 两个工具可独立打开、独立校验；prj 负责最终构建入口。共享事实只读传递，禁止双方互相写入对方配置。不增加运行时层、通用设备管理器、重复状态缓存或第三个配置中心。

~~~text
                  产品开发人员
             ┌────────┴─────────┐
             v                  v
   ┌─────────────────┐ ┌─────────────────────┐
   │ prj 工程工作台   │ │ CAN / DBC 工作台     │
   │ Kconfig/模块/板卡│ │ 网络/报文/路由/信号组 │
   │ 角色/构建/链接   │ │ 诊断/NM 通信参数     │
   └────────┬────────┘ └──────────┬──────────┘
            │ 只读工程能力 ──────>│
            │                    │ 生成、检查
            │<────通信产物清单────┘
            v
   一份编译计划 (源文件/Include/宏/分组/链接)
            │
            v
   Keil .uvprojx + SCT + config.h
            │ Before Build 一致性校验
            v
   AC6 → AXF/HEX/MAP → After Build → 角色规定的交付物
~~~

### 1.1 两个界面分别显示什么

| prj | can_dbc_tools |
|---|---|
| 选择工程名/板卡/角色、Kconfig 树、模块依赖 | CAN 通道/本机节点、DBC 导入及差异报告 |
| 模块源码、Include、宏、占用资源、Keil 分组预览 | 报文方向、周期、超时、事件及运行时周期策略 |
| 引脚复用、物理器件/外设实例、启动及链接布局 | 波特率、采样点、邮箱预算、路由和地址冲突 |
| 产品业务源文件显式登记、生成/刷新 Keil | RTE 信号、RX/TX/事件组、生产者、类型和映射 |
| 跳转到通信工作台，显示其校验结果和产物 | C/H 预览、生成、过期检查、生成批次恢复 |

prj 可以展示通信摘要，但摘要不可编辑。CAN 工作台发现驱动或引脚缺失时显示原因和返回 prj 的入口；不代替用户开启驱动。保存配置、生成文件、编译、烧录四项操作保持独立。

## 2. 输入、输出与唯一所有者

下表为标准工程的目标合同；文件不存在时不预建空目录。路径均相对于工程根，仓库公共文件除外。

| 对象 | 唯一配置/维护者 | 消费方式 |
|---|---|---|
| tools/prj/catalog/Kconfig | prj/框架维护者；模块开关、依赖、类型与默认值 | Kconfiglib 求有效值 |
| tools/prj/catalog/modules.json | prj/模块维护者；模块源码、Include、必要宏、角色约束 | 构建计划；不再存一份开关值 |
| catalog/cvm0146/platform.json、pins.json | prj 平台目录；芯片能力及已核实的引脚复用 | 资源检查及启动/SDK 文件装配 |
| templates/common/cvm0146 与三角色模板 | prj；公共骨架、启动角色及链接布局 | 只读，生成时引用 |
| project.json | prj 管工程身份、模板、板卡；开发者选择业务 sources/include_dirs | 项目级清单；不抄 Kconfig 或 DBC 数据 |
| config/project.config | prj/Kconfig；产品实际功能开关与栈堆等全局参数 | 生成有效宏与框架选源 |
| config/board.json | prj 板级页；芯片引脚、CAN 实例/收发器接线、时钟及物理资源 | 通信工具只读硬件能力；board.c 实现上电和错误处理 |
| config/can/can.json | can_dbc_tools；CAN 专用参数、节点、报文覆盖、诊断/NM 地址及预算 | 通信计划；不得写板级接线或 Kconfig |
| config/can/*.dbc | 矩阵维护者/导入文件；ID、DLC、格式、位布局、缩放等 | CAN 工具解析，默认不改原始 DBC |
| config/can/signals.json、bindings.json | can_dbc_tools 信号模型与绑定 | RTE 类型、组、原始码/业务映射 |
| src/、board/、tests/ | 产品开发者 | 手写功能、硬件初始化、各模块调度；模板只在新建时播种 |
| generated/ulp/config.h、generated/board/ | prj | C/ASM 目标与板级代码；禁止手工修改生成物 |
| generated/can/ | can_dbc_tools | CAN/CanIf 配置、codec、DbcComm、RTE 等；prj 只读 |
| generated/prj/manifest.json | prj | 自己负责的产物摘要及刷新保护 |
| linker/*.sct、<name>.uvprojx | prj | 单套链接布局与 Keil 构建计划 |
| obj/、dist/、个人 IDE 设置和设备日志 | 编译/交付工具或开发者 | 不作为工程模板输入；通常不提交 Git |

CAN 参数按归属进一步划分：PTE5 实际接到 CAN0_TX 是板级事实；CAN0 是否编译、是否编译 CanIf/ISO-TP/UDS 是 Kconfig；CAN0 500 kbit/s、收发邮箱规划、诊断地址和 DBC 信号属于通信配置。时钟频率由平台/工程决定，CAN 工具用该值计算位时序，不能另存一份可独立编辑的时钟。队列容量若目前由 Kconfig 宏控制，继续由 Kconfig 所有，通信页面仅显示并校验；未来确有分通道需求时一次迁移，禁止两个来源并存。CAN 通信层的诊断应用服务权限、业务策略及初始化顺序由产品 C 实现，不让 DBC 工具生成任意业务代码。

## 3. prj：Kconfig 与构建计划

### 3.1 选择功能 → 源码和 Include

Kconfig 回答“启用哪些模块”；模块清单回答“该模块使用哪些文件”。两者通过唯一 symbol 关联。选中时按同一份有效配置决定编译，不扫框架目录猜测源文件；关闭时不引入仅由该模块使用的文件。公共 SDK 文件因多个模块依赖时只编译一份。

当前独立工程 GPIO 试点真实合同如下（简化显示，实际以 modules.json 为准）：

~~~text
project.config: CONFIG_MOD_GPIO=y
       ↓ tools/prj/kconfig.py → CONFIG_MOD_GPIO=1
modules.json: gpio.option = CONFIG_MOD_GPIO
       ↓ tools/prj/modules.py resolve
sources:
  src/drivers/gpio/gpio_cvm0146.c
  src/cpu/cvm0146/sdk/drivers/pins/pins_drv.c
  src/cpu/cvm0146/sdk/drivers/clock/clock_drv.c
includes:
  src/include
  src/lib/uv5
  src/drivers/gpio
       ↓ project.py compile_inputs + platform + product + CAN outputs
Keil: UFM Drivers + IncludePath + generated/ulp/config.h
~~~

逐模块扩展 GPIO→其他已验证驱动→CAN/CanIf→DbcComm/RTE→ISO-TP/UDS/NM 等。依赖图按真实源码核对，不借此修改模块接口。Kconfig 描述可见性/依赖；modules.json 记录模块实现文件和实际依赖约束，优先以 Kconfig 为功能依赖来源，不另维护第二套可独立修改的依赖逻辑。不存在的文件、未知 symbol、未满足依赖、角色不支持或隐式降级必须报错，不生成半工程。是否采用自动选择依赖由明确 Kconfig 规则决定；界面要解释选择结果。

特别注意现有旧工程的 CONFIG_DRIVER_* 等宏与新工具 CONFIG_MOD_* 是否相容；关闭宏生成 0 与旧代码使用 #ifdef 的语义可能不一致。迁移前按模块扫描实际 #if/#ifdef 和 Make 选择条件，确定一个规范并验证开启/关闭两个方向。旧 Make/Tk 路径保留，不为新工具复制整个旧构建逻辑；未迁移模块不能宣称可用。

### 3.2 编译计划与路径

| 来源 | 文件范围 | 预期分组 |
|---|---|---|
| 产品 project.json | 显式列出的手写 C/必要汇编及目录 | Application、Board |
| 模块清单 | 已开启的驱动、协议、基础服务、原厂依赖 | UFM Drivers、UFM Middleware、UFM Core |
| 平台与角色 | 唯一 startup/SystemInit 等，实际 SDK 源码 | CVM0146 Startup/SDK |
| CAN 生成产物清单 | 精确的通信 C 与公共头目录 | CAN & RTE |

Include 顺序为产品 generated（当前 ulp/config.h 优先）、产品 src/board、已验证生成目录、已启用模块公共目录、SDK 目录；保留必要私有目录，不把所有产品头文件目录加入全局搜索。路径相对于产品或仓库，去重保持顺序，拒绝越界、重解析点和同名头遮蔽；编译单元、入口、启动、向量与链接区域必须唯一。Keil 分组是展示，不是另一配置来源。

单一编译计划同时导出 C/ASM 所需宏、Include 和源码，避免 .uvprojx 与 config.h 不一致。产品新增文件可扫描提示，但需显式登记。模板不会在刷新时覆盖 main.c、board.c、用户文档或 Keil 个性化设置。

### 3.3 角色与构建挂钩

当前 LAYOUTS（project.py:20–24）为 standalone 0x0/0x100000，Boot 0x0/0x10000，APP 0x10000/0xDF800；为工程工具现有布局证据，不等于新的量产 Boot 合同。未来统一由经评审的共享布局定义派生 SCT、Keil 地址、版本区域、镜像处理与边界检查，不能在 CAN 工具中复制。

Before Build：检查已保存配置、生成状态、模块和链接归属、配置头及来源摘要；如有需要按照既有工程约定生成版本头。默认拒绝不一致，不在编译前静默修改产品配置或 .uvprojx。After Build：检查编译返回与实际产物，然后按角色执行已批准的脚本（Boot 的 flash_driver 产物、APP 已规定格式的 SREC 等）；具体生成算法由 Boot/APP 专项设计负责，本文件不改变升级协议或已经暂停的实验。

## 4. can_dbc_tools：通信生成流水线

~~~text
DBC + can.json + signals.json + bindings.json
          + 只读板级与已启用模块能力
                          ↓ validate / plan
报文方向、位宽/格式、ID、超时、周期/事件、信号组
控制器/过滤/邮箱/路由、诊断与 NM 地址冲突
                          ↓ render
can_cfg / canif_cfg · dbc_generated_canN · dbc_binding_canN
dbc_bindings · comm_signals · rte_comm · rte/app_signals
                          ↓ publish
generated/can/ + 产物清单（建议）→ check
~~~

- 每路独立 DBC codec，各自符号前缀；应用模型定义语义类型、组及生产者，绑定定义业务与线格式对应。业务对通信通过已有轻量 RTE 接口，不生成硬件驱动或产品决定。
- 同一通道匹配 CAN ID、IDE、DLC、报文方向、过滤/路由，以及诊断和 NM 地址；区分禁止与显式、合理的共享，明确诊断资源在所选角色和模块开关下有效。
- DBC 更新保留既有应用语义复核及批次发布规则。保留现有 DBC-07 的事务目录保护；校验失败不修改现有生成物，不将试算候选区作为正式输出。
- 目标 standard 模式应根据已选择能力产出必要文件，而不是把产品名字写死。具体生成列表以各产品需要为准；没有 DBC 的纯诊断 CAN 工程也可存在，但必须有明确通信输入与所需配置，不强制生成 RTE。

## 5. 工具间接口与调用关系

保留现有 can_dbc_tools 的 validate / generate / check 等 CLI 与 GUI；prj 负责提供工程路径，并读回检查结果。工具间建议以最小文件合同连接，不把两个 GUI 合并，不在 prj 重新解析 DBC。

### 5.1 输入合同

现有标准产品约定入口 config/can/can.json，output = ../../generated/can，hardware_profile = standard。prj 只识别入口、解析并限制输出根为本产品 generated/can、传递只读工程能力。若需要明确能力参数，优先复用 config/project.config 与 config/board.json 的派生只读摘要；不让 CAN 工具自行执行工程构建，也不让它写这些文件。

### 5.2 输出合同（目标，尚未实现）

建议由 CAN 工具在同一批发布中增加 generated/can/manifest.json。只列实际参与构建的文件及其摘要，不新增固件运行时代码。最小概念示例如下；文件名实际由 render 结果决定，不代表当前已生成。

~~~json
{
  "schema": 1,
  "generator": "can_dbc_tools",
  "input_digest": "<配置与DBC内容的摘要>",
  "sources": ["dbc_generated_can0.c", "dbc_binding_can0.c", "rte/app_signals.c"],
  "include_dirs": [".", "rte"],
  "requires": ["CAN0", "CANIF", "DBC"],
  "files": {"dbc_generated_can0.c": "<sha256>"}
}
~~~

files 必须完整覆盖本批受管文件（不含自身），上例只展示一个条目。所有路径相对 generated/can；requires 使用经评审的能力标识而非任意 C 宏，prj 映射有效 Kconfig 检查。输入摘要覆盖实际使用的 JSON/DBC、模板与生成器版本、会影响产出的工程能力；无关配置变化不要求重新生成通信代码。prj 读取确切 sources/include_dirs，核验摘要、依赖、文件存在性、受管根、事务未进行；只包含清单列出的源码，不对输出根执行 rglob 加入任意 .c。CAN 工具独占这个 manifest，prj manifest 只记录依赖的版本/摘要，不替 CAN 工具修复。

可先用现有生成器 render/校验结果得到明确清单，再决定是否持久化上述单个 manifest；不要为了格式再造一套生成计划。最终必须满足“生成批次不完整、产物过旧、手工附加 .c 均不能被静默编译”。

### 5.3 生命周期与失败处理

~~~text
新建无CAN → prj 校验/生成 → Keil 可编译
选择CAN → 保存工程配置 → 打开通信工作台
                 ↓ 配置完成
           validate → generate → check
                 ↓                  ↘ 失败：保留旧产物、禁止放行
          prj refresh → 核对编译计划 → Keil Build
                 ↖ DBC/模块/板级配置变更时重新检查
~~~

生成和刷新同一工程互斥；预览后输入或输出变更时重新预览。无 CAN 能力、存在过期生成物时不能因为目录存在就编译 CAN 文件；启用 CAN/RTE 且必需配置/产物缺失时不能默默生成空工程。明确选择关闭 CAN 时保留其人工配置及生成物由 CAN 工具管理，不加入 Keil；重新启用时重新 check。生成失败不删除其他工具产物，构建失败不声称成功交付。

## 6. 现状核查及后续最小整改

2026-12-30 本地只读核查：HEAD b348702（PRJ-01），工作区已有 prj、CAN 工具及模板未提交改动，因此以下行号指本次读取的工作树，并非远程 main。保留用户修改。

| 当前实际入口/行为 | 取舍与需核实事项 |
|---|---|
| tools/prj/kconfig.py:46–67、catalog/Kconfig；modules.py:18–49、modules.json | 保留标准 Kconfiglib、模块清单、GPIO 试点。仅登记 GPIO；后续核对宏、依赖和 Include 再逐步开放模块 |
| project.py:146–172、175–246 | 保留单一 make_plan、compile_inputs、角色与变更预览；继续以它为编译计划入口 |
| tools/prj/can.py:10–57 | 已实现只读收集和路径限制。但目录不存在返回空，现有 rglob 收集全部 .c；需改为显式生成合同，结合 Kconfig 拒绝缺失/过期，不读取事务中间态 |
| can_dbc/project.py:130–138；generator.py:366–374 | 已接受 standard profile。**当前 standard 分支不生成根 Makefile，也跳过 render_product 硬件生成**。不能据此声称标准新工程已具完整 CAN/CanIf 配置，后续先识别哪些是通用硬件输入，哪些仅属于三个旧产品 |
| generator.py:416–424、batch.py | 已有 render/check/事务 publish；优先沿用，避免第二个生成器 |
| project.py:74–80 与旧 scripts/prj.py/Makefile | 新 config.h 定义全部有效值（包括 0），旧构建关闭项通常不定义。迁移前逐项比对，不允许同一模块被错误启用 |
| project.py:249–292 | 已有候选目录和普通异常回退，prj 生成产物有独立摘要；后续检查预览过期与中断恢复，不笼统承诺掉电原子性 |
| templates/common/cvm0146 + 三角色模板、keil.py:19–63 | 保留公共骨架/角色差异；挂钩、链接布局和产物接口另有专项规范，本轮不改 |

## 7. 实施顺序与验收（本阶段只评审设计）

| 单元 | 内容 | 放行标准 |
|---|---|---|
| P0 | 本文评审、确定两者所有权与接口 | 无一事实双写；确认 standard 与历史工程边界 |
| P1 | Kconfig + 模块清单逐步补齐 | 每个新开放模块开启/关闭均匹配实际有效宏、源码与 Include；未知依赖拒绝；最小 AC6 构建 |
| P2 | CAN 的显式生成清单与 prj 只读接入 | 缺少/过期/活动事务/越界/陌生 .c 均拒绝或排除；无 CAN 工程不带入 CAN；现有生成入口仍可独立运行 |
| P3 | 标准通信配置生成与板级能力交叉校验 | 一个 CAN0 标准产品与 CAN0+CAN1 产品；应用信号/事件、诊断专用配置按已具备能力验证，不将模拟结果称实板成功 |
| P4 | Keil 构建放行与交付、实际使用体验 | 三角色构建（仅已完成模块）；Before/After Build 对应角色；既有 EVB、TurnLamp、Body Demo 回归不降级；必要功能在独立台架验证 |

各单元先审查、做必要的非硬件测试与 AC6 构建，再按实际变更决定板测；纯工具和文件归属问题不重复进行无关硬件测试。执行时按 coding.md/docs.md 规范、双独立审查、分单元记录文件与提交。SDK/reg 保持原厂，不在此次工作范围。P0 完成不意味着 P1-P4 实现或批准修改旧工程。

## 8. 待确认项

1. 模块清单使用现有集中 modules.json 逐步扩充即可，还是实际增大后拆成模块旁边的清单？建议先集中，避免过早拆分。
2. 采用固定 config/can/can.json 路径还是 project.json 可选引用？建议当前固定路径保持兼容，只有真实出现多配置入口需求才引入引用字段。
3. CAN 产物建议采用明确 manifest 合同；是否还为标准工程输出 Makefile？建议不为 Keil-only 标准工程生成无用根 Makefile，旧产品仍保持现状。
4. 旧 Make/Tk 与新 Kconfiglib 迁移节奏：保持原三产品独立回归，待标准工程模块使用成熟，按产品迁移，不一次删除旧构建入口。

**证据边界：** 本文为设计稿；本次只核查源码，没有移动文件、修改工具、构建、烧录、提交 SDK 或运行 Bootloader 升级。

