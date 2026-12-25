# 目录、构建、生成与交付

> 当前目标入口以 [UFM 单平台构建与历史平台归档](UFM单平台构建与历史平台归档.md) 为准：CVM0146 / Keil UV5 / ARM Compiler 6。本文以下内容保留原构建与历史迁移说明；旧平台与 IAR 目标流程不再属于当前受支持入口。验收见 [S0—S2 单平台专项](../07-评审与验证/平台收缩验收/S0-S2-CVM0146单平台验收.md)。

## 现有入口

[根 Makefile](../../Makefile) 读取当前 .config、make.env、[源码清单](../../src/Makefile) 和 [模板选择](../../templates/Makefile)。[配置脚本](../../scripts/prj.py) 在 configs 下按文件名查找预设。[主菜单](../../src/Kconfig) 使用仓库自己的 tkconfig。不能假设 Linux Kconfig 的所有语法都可用。

在具备 Make、POSIX shell、Python 3、lxml、Tk 和仓库配置工具的独立工作副本中，先确认当前配置有备份。选择 EVB 使用 `make cvm0146_config`，调整已有选择使用 `make xconfig`。该流程会清除或重写活动配置，也可能把 .config 写回源预设。保存后用串行 `make prj` 生成工程。CVM0146 当前预设选择 UV5，打开 build/project.uvprojx 后再用目标工具链编译。IAR 走 build/Project.ewp。生成工程成功不能证明目标已编译。

当前多个步骤会修改同一工程文件，暂不并行执行。重建前保存个人调试设置。根 Makefile 已强制串行，生成时会重新复制模板。普通 clean 没有明确覆盖 Keil 的 build/obj，切换产品时用隔离的干净工作目录验证。不要在日常工作树上试验清理与导出流程。

## 按变更原因决定文件放哪里

| 内容 | 当前 | 首次迁移建议 |
|---|---|---|
| MCU、SDK、外设 | src/cpu、src/drivers | 保留。确有跨 MCU 复用的外部器件再提到 src/devices |
| 中间件 | src/mid，父级直接选择各模块 | 增加 mid 自己的 Kconfig 和 Makefile，按能力和依赖开放选项 |
| EVB 入口和硬件 | [产品目录](../../src/tasks/cvm0146_evb/README.md) 放入口、板级、IO、策略和诊断适配 | 新产品在 tasks 下新增同级目录，父级只选择目录 |
| EVB 通信输入 | [工程 JSON](../../src/tasks/cvm0146_evb/config/cvm0146_evb.json)、模型、绑定和两份矩阵都在 config/ | 工程内路径相对 JSON，复制产品后修改实际配置 |
| EVB 生成结果 | [产品清单](../../src/tasks/cvm0146_evb/Makefile) 选择本产品 generated/ | 只引入一套绑定头，工具输出文件不手工维护 |
| Bench | [独立工程](../../tools/can_dbc_tools/cvm0146.json) 和 generated/ | 迁移期留作回归样本，后续归入示例或可构建的测试产品 |
| 通用算法 | 部分在 tasks 根目录 | 真实复用后放 src/app/。不要为了移动目录改变 EVB 的行为 |
| 开发资料 | 测试、产品说明散落 | 框架说明放 docs，产品说明随产品，模块说明就近，工具测试留在工具侧 |

先沿用 tasks 作为唯一产品入口。products 是候选新名字。禁止让同一产品长期在两个目录分别演进。文件少时 C 和头文件放同一目录，不加空的 src、inc、core 层。公开接口由模块声明包含路径，产品不通过多级相对路径读取私有头。将所有产品目录加入全局头文件路径会让同名文件互相遮蔽。

## 一个事实只配置一次

EVB 的开关类型来自 [src/Kconfig](../../src/Kconfig)。[工程检查](../../scripts/prj.py) 从这里沿 source 读取 bool、define_bool 和 choice，包含未选中的分支。添加驱动时在对应 Kconfig 声明即可。若新增声明语法，需要同步更新读取逻辑和测试。

开关写成 `CONFIG_DRIVER_ADC0=y` 或 `CONFIG_DRIVER_ADC0=n`，也可省略关闭项。不要写成数字或在值后留空格。Make 用 y 选源，生成头文件中开启项必须恰好定义一次且值为 1，关闭项不定义。队列长度、超时和 FIFO 大小等继续使用数值。非 EVB 预设沿用原规则。

| 唯一人工来源 | 负责 | 派生或检查 |
|---|---|---|
| configs 中的预设和 Kconfig 选项 | MCU、驱动、协议开关、产品和调试功能 | .config、autoconfig.h、构建副本必须来自同一次选择 |
| 板级定义 | 引脚、实例、时钟、DMA、板卡差异 | 按所选驱动检查资源可用性 |
| DBC | ID、帧格式、DLC、位布局、比例、已有周期 | 生成编解码和固定表，覆盖周期须明确报告差异 |
| 产品通信 JSON | 通道关联、网络节点、默认和例外超时 | 对照已启用驱动检查，允许只有诊断或裸驱动的通道 |
| 应用定义与绑定 JSON | 类型、单位、字段对应关系及失效处理 | 检查映射完整性、枚举、范围和多写者 |
| 模块 Makefile | 将已选功能映射为编译文件 | 不手写报文数量、生成文件清单或协议参数 |

当前 EVB 的诊断地址还出现在保留 ID 与产品定义中。目标是从一个诊断地址定义派生路由和冲突检查。迁移前做一致性校验。队列容量暂留 Kconfig，若改为分通道配置，同步移除旧容量来源。

## 新建或迁移一个产品

1. 在 configs 选唯一文件名，确认按名字递归搜索不会选到另一产品。同名预设会在切换前报错，原活动配置保留。
2. 注册产品 Kconfig 和 Makefile。列板级资源，选择实际使用的外设和协议。确认驱动已准备好后再开放回调。
3. 复制产品所需的人工输入，重新绑定板级和矩阵。保留节点语义，检查业务单位。用生成器产生本产品目录和清单，不复制别的产品的生成结果当源文件。
4. 先更新配置相对路径、头文件、[主机测试](../../tools/can_dbc_tools/tests/test_tool.py)、scripts/check_cvm0146 系列与文档。再核对 Keil/IAR 分组及同名源文件。保持原预设仍能选择同一产品。
5. 干净生成目标工程，对比迁移前后源文件、宏、包含顺序和链接布局。执行 [验收](testing.md)。功能改动另做一批。
6. 在隔离副本验证导出。[源码导出器](../../scripts/src.py) 按选中对象和目录取文件。可编译包需带齐生成源和头、工程及链接输入。可继续开发包另含 DBC、JSON、工具版本、文档及再生成步骤。检查导出包离开原仓库仍能构建。

## 调试和量产

当前 [CAN 配置菜单](../../src/drivers/can/Kconfig) 在 CVM0146 下引入 [CanIf 菜单](../../src/mid/canif/Kconfig)。迁移菜单时先保持现有平台可用范围，验证其他平台后逐个开放。Shell 总开关为 CONFIG_LIB_SHELL，CONFIG_CMD_SHELL 只管内置命令。独立命令源同时受总开关、模块和命令开关控制。EVB 预设增加 CRC_CMD、WDG_CMD、NVM_CMD、EVB_LIS_CMD、EVB_RGB_CMD、EVB_EEPROM_CMD。旧配置缺少这些宏时对应命令关闭，需重新选择预设或在菜单中启用。检查 can_jcmd、板级 LIS、WDG、NVM、Bench 和观察者，不能只搜索文件名后缀。

量产保留产品需要的 UART、诊断和错误处理。移除命令注册、测试注入、命令字符串、专用缓冲和调试监听。保留现有产品预设，先建立可复现的无 Shell 变体验证，避免两个独立副本长期漂移。

## 第二批无界面验证

只在独立副本运行。先执行 python scripts/prj.py cfg cvm0146.config。找不到或重名会停止并保留原配置，成功切换会移除旧 autoconfig.h。需要测试变体时只编辑副本的 .config。接着执行 python scripts/tkconfig/cfgc.py .config autoconfig.h，再执行 make prj。该转换只适用于已确定取值的预设，不计算菜单默认值。生成前检查主要模块和命令开关是否与头文件匹配。当前 EVB 的 DBC 要求 CAN0 和 CAN1，只有 CAN0 和 CAN3 时明确拒绝，诊断可只开 CAN0。

本机使用 Git Bash 和 mingw32-make，设置 MSYS2_ARG_CONV_EXCL 为 *，传入 `SHELL=<本机 Git Bash 的 bash.exe 路径>`、TOP_DIR 为副本绝对路径（正斜线），PYTHON=python。make export 会重新生成工程并替换 export-src。CVM0146 UV5 导出时需要可读的 Git 元数据，prebuild.py --export 在导出目录生成版本头，独立工程关闭 Git 预构建。导出保留 SDK 头、私有头和链接脚本，使用 build/ulp/config.h。

复现本批时，原工程构建与导出均设置 SOURCE_DATE_EPOCH=1797742773，时间按 UTC 写入。日常不设置时使用本地时间。用 python scripts/check_evb_export.py export-src --reference . 对照同配置、同版本时间的原工程。普通导出只用于编译，[第七批交付包](阶段验证/stage7.md)另附生成工具和输入。在包根目录执行 python tools/can_dbc_tools check src/tasks/cvm0146_evb/config/cvm0146_evb.json，明确选择 EVB。
