# UFM 工程创建工具

PRJ v3 支持在 Windows 新建和刷新 CVM0146 EVB 三种启动工程。默认生成到仓库的 project 目录。生成和编译均不需要 Make、Tk、旧脚本或示例产品。

## 启动

Windows 需要 Python 3.12、Python 启动器和 Microsoft Edge WebView2 Runtime。首次安装依赖时在仓库根目录运行以下命令。

~~~powershell
py -3.12 -m pip install -r tools/prj/requirements.txt
~~~

双击 [start.bat](start.bat)。也可以在仓库根目录执行下列命令，启动同一窗口。

~~~powershell
py -3.12 -B tools/prj
~~~

1. 在“新建工程”填写工程名并选择启动模板。只接受英文字母开头的字母、数字和下划线组合，最多 48 位。
2. 查看右侧“工程文件”和“编译分组”，确认目标路径，点击“生成工程”。
3. 点击“打开 Keil”，或直接打开 project 下同名目录内的 uvprojx。需要已安装 Keil µVision 5、Arm Compiler 6 和 CVA.M01 设备包。按钮使用 Windows 的 uvprojx 文件关联。
4. 在 Keil 执行 Rebuild。build/obj 下应得到 AXF、HEX 和 MAP。工程引用仓库相对路径，不要单独移动产品目录。

## 启动模板与迁移

工程名与启动模板分开选择。已有工程按 project.json 恢复模板，禁止在刷新时切换角色。

| 启动模板 | Flash 起始地址 | 可用长度 | 链接文件 |
| --- | --- | --- | --- |
| cvm0146 | 0x00000000 | 1024 KiB | link/<工程名>.sct |
| cvm0146_bootloader | 0x00000000 | 64 KiB | link/<工程名>.sct |
| cvm0146_app | 0x00010000 | 894 KiB | link/<工程名>.sct |

独立工程使用全片，不能与 Boot 共存。旧 v1 的 Boot 和 APP 只预留版本区，不支持升级。新建默认 v3，支持相同的配套启动和升级；已有 v1/v2 按原版本和路径刷新，不自动迁移，见下一节。APP 需由匹配的 Boot 初始化时钟及 FPU 后交接，不能独立冷启动。工具不下载固件。

移动时整体复制 UFM，保留 project、src、tools、templates 的相对位置。启动脚本从自身定位仓库，Keil 从工程文件所在目录解析源码、头文件、SCT 和输出路径。换电脑需要另装工具链和设备包。build/（旧工程 obj/）与个人调试文件可留在原机器，迁移后直接 Rebuild。

## 新建与构建（模板 v3）

三种启动模板均使用 project.json 显式登记源文件，默认一个目标。业务目录为 app/（Standalone/APP）或 bootloader/（Boot）。board/board_bsp.c/h 承担真实板级资源准备；复杂板级实现（例如 boot_target）保持独立。link/<name>.sct 由 PRJ 生成；generated/ulp/config.h 与 generated/prj/manifest.json 的权责不变。新建默认 debug_update_flash=false；需要进入 Debug 自动下载的产品可在 project.json 显式设 true 后刷新。生成/打开工程本身不刷写设备。

同一个编译计划先按既有效 Kconfig/通信清单选择源文件、包含目录、宏，再按真实路径重组 Keil 树：CPU、board、drivers、mid、lib、generated、产品业务、main。每个模块有实际编译单元时才出现，SDK 源不重复；绝不为显示目录而扫描加入其他源码。刷新不覆盖手写 C/H、README、配置和 build 目录，仅更新受管生成物。

APP/Boot v3 延续 v2 的实际 EVB 绑定、共享 UDS/ISO-TP 和已验证单槽升级；不增加诊断入口、权限或 FlashDriver。原厂 SDK/reg 不改。Standalone 不套用配套镜像规则，也不强制 SREC。

BeforeMake 先撤销本次成功标记，在 build/obj/ 生成独立版本文件。AfterMake 对同批实际 AXF/HEX/MAP、真实编译输入进行检查；配套镜像还检查角色、区域、栈、交接区、Boot RAM 闭包与版本记录，build/artifact/app.bin、app.srec（Boot 为 bootloader.bin、bootloader.srec）、manifest.json、verification.json 均在独立产物目录。角色交付文件名沿用既有上位机严格清单合同，Keil 原始 AXF/HEX/MAP 则采用实际工程名。Standalone 仅生成实际原始输出验证报告，不生成伪升级产物。失败时旧 BIN/SREC 不代表可放行。

~~~powershell
py -3.12 -B tools/prj/build/check_pair.py project/PilotBoot/build/artifact project/PilotApp/build/artifact
~~~

配对只检查内容、共享 CAN0、交接区、版本格式和输入一致性，不是升级授权或实板结果。旧 v1/v2 保留原 src/、board/board.c/h（适用时）、linker/、obj/<role>/ 路径和旧验证/清单名称，刷新不自动重命名。旧 v2 配对入口仍可用：

~~~powershell
py -3.12 -B tools/prj/build/check_pair.py project/PilotBoot/obj/bootloader project/PilotApp/obj/app
~~~

## 后续修改

| 位置 | 用法 |
|---|---|
| app/main.c（Boot 为 bootloader/main.c）、board/ | 由开发者维护。普通源码内容变化直接编译 |
| project.json | 在 sources 登记当前角色业务目录或 board 下的 C 文件。新增头文件目录写入 include_dirs，路径用 / |
| config/project.config | 支持修改 CONFIG_STACK_SIZE、CONFIG_HEAP_SIZE（0x 开头、8 字节对齐）和已登记模块开关 CONFIG_MOD_GPIO、CONFIG_DRIVER_CRC、CONFIG_MOD_TIME、CONFIG_DRIVER_CAN0..3、CONFIG_CANIF、CONFIG_DBC（y/n） |
| config/board.json | 固定 CVM0146 EVB；pins 记录实际板子选用的引脚、复用功能、逻辑名与初始电平，由“板级引脚”页面维护 |
| generated/ulp/config.h、link/*.sct、uvprojx | 工具维护。请勿手改，刷新发现冲突会停止 |
| generated/prj/manifest.json | 记录上述三个文件的上次生成摘要，随工程保存 |

修改清单或配置后，在“已有工程”选择产品，点击“重新检查”，确认差异后点击“刷新工程”。如果 Keil 已打开该工程，请先关闭再刷新，防止 IDE 回写旧内容。未在清单登记的业务文件不会自动加入工程。工程无变更时可以直接打开 Keil。

刷新只处理生成器负责的文件。用户修改过的生成文件须先核对并恢复，工具不会直接覆盖。不要删除生成清单或同时用多个窗口修改同一产品。窗口使用本地页面，WebView2 的缓存位于 %LOCALAPPDATA%\\UFM\\prj\\WebView2。

## 维护与验证

- [统一设计](../../docs/06-开发与交付/配置工具预研/PRJ-00-工程生成器与产品目录设计.md)
- [PRJ-01 验收记录](../../docs/07-评审与验证/PRJ-01-CVM0146独立工程生成验收.md)
- [平台输入](catalog/cvm0146/platform.json)、[标准 Kconfig](catalog/Kconfig)、[模块清单](catalog/modules.json)、[启动模板 v3](../../templates/cvm0146/v3/template.json)、[Keil 骨架](../../templates/common/cvm0146/Project.uvprojx.in)

## PRJ-02 模块选择

`catalog/Kconfig` 是模块开关的唯一定义，`catalog/modules.json` 只记录启用模块对应的源文件、包含目录和依赖。新建时勾选模块会写入对应 Kconfig 选项；已有工程在界面勾选则直接保存该行到 `config/project.config`，再点击“重新检查”确认差异。两者共用 `make_plan`，生成的 `config.h`、Keil 宏与实际模块路径分组（旧版本仍用原分组）来自同一次 Kconfig 求值。

平台时钟和栈堆以外的参数由模板锁定；未登记的配置键、非法字面值、未满足的启用依赖、角色禁止或缺失模块源文件会在预览阶段停止，不会生成半成品工程。启用的布尔开关在 `config.h` 定义为 1，关闭的不定义；数值 0 保留。按实际用途选择：

| 模块 | 选项 | 可用范围 |
|---|---|---|
| GPIO（独立工程） | CONFIG_MOD_GPIO | 编入 GPIO 公共 API、CVM0146 后端及 SDK 引脚/时钟依赖；只开放独立工程。APP/Bootloader 启动交接尚未验证，拒绝启用 |
| 软件 CRC | CONFIG_DRIVER_CRC | 编入 `crc_compute()` 与软件 CRC16/32 实现。使用 `ulp/crc.h`；`CRC_AUTO` 走软件，`CRC_HARDWARE` 返回不支持，不启用硬件 CRC 或 Shell |
| 1 ms 系统时基（独立工程） | CONFIG_MOD_TIME | 复用 time_cm4.c 与时钟驱动，强 SysTick_Handler 仅推进时基；需显式初始化。APP/Bootloader 暂不支持 |
| Classic CAN0..3（独立工程） | CONFIG_DRIVER_CAN0..3 | 每路选择现有 MCU 驱动，SDK FlexCAN 与 clock 源文件共用；需手工绑定和初始化、不自动开通收发 |
| CanIf（独立工程） | CONFIG_CANIF | 依赖至少一路 CAN 与 CONFIG_MOD_TIME，静态队列/路由与前台调度由产品管理 |

加入源文件只代表参与编译，运行时初始化仍由产品代码负责。ADC、PWM 与 CAN 配置生成联动尚未开放。

### GPIO 使用合同

新建独立工程并选择 GPIO，`board/board_bsp.c` 提供一次性的 `board_gpio_init()`。它只绑定原厂时钟和端口驱动的对象，再调用已有 `gpio_init()`，不会重配 PLL 或初始化无关外设。默认不注册任何引脚，不自动调用这个函数，也不自行驱动输出。

产品在 board_bsp.c 中按实际板级接线声明 `GPIO_DECLARE*`（至少一项）；在 main 中按下列顺序调用。下面的引脚与名称仅作 API 格式示意，必须根据实际硬件选择；输入模式不代表其他外设的配置。

~~~c
/* board_bsp.c: add only after confirming the physical pin and mode. */
#if CONFIG_MOD_GPIO == 1
GPIO_DECLARE(GPIO_DIN, PA12, INPUT_1)
#endif

/* main.c: after the SDK SystemInit. */
#if CONFIG_MOD_GPIO == 1
if (board_gpio_init() != 0) {
    for (;;) {
        board_idle();
    }
}
#endif
~~~

成功后可调用 `gpio_handle()`、`gpio_set()`、`gpio_read_checked()` 等已有 API；未初始化、无有效描述项或初始化失败时不得继续正常 IO。原有名字查找使用 AC6 的 `__gpio$$Base/Limit`；使用公共接口必须实际登记引脚，不为链接而插入虚假占位 GPIO。标准 Keil 模板将未定义段符号 L6330W 提升为链接错误（--diag_error=6330），防止缺少声明却产出可误用的 HEX；无需 GPIO 的最小工程不受影响。板级描述由产品 C 代码维护，目前 pinmux 页面只生成名称/引脚宏，不会自动增加 GPIO_DECLARE。已创建工程刷新不会覆盖 board_bsp.c/h（旧 v1 为 board.c/.h），应显式比较新种子并合入初始化函数；关闭选项时不编译 GPIO API，调用需由其开关保护。

### 系统时基使用合同

独立标准工程启用 CONFIG_MOD_TIME 后，编译已有 time_cm4.c；不引入 sys_cvm0146.c、全量 Mcu_Init、WDG、Shell 或软件定时器链。与 GPIO 同时选择时共用一个 SDK 时钟驱动编译单元和 board_bsp.c 内部 clock handle 绑定函数，绑定仅填写 SDK 句柄，不重新配置 PLL。两个初始化入口均应在单一前台启动流程中各调用一次，先完成时基，再配置依赖它的产品外设，不在 ISR 或运行中重复调用。

~~~c
#include "board_bsp.h"
#if CONFIG_MOD_TIME == 1
#include "ulp/sys_time.h"
#endif

/* main, after SystemInit and the C runtime */
#if CONFIG_MOD_TIME == 1
board_time_init();             /* Time startup failure does not return. */
uint32_t now = time_now_ms();  /* Zero is a valid raw timestamp. */
#endif
~~~

board_time_init() 复用 time_init() 的核心频率、PRIMASK/BASEPRI/FAULTMASK 及 SysTick 配置校验。失败时保留当前实现的 fail-stop，不悄悄进入正常控制。时基仅在显式调用后启动；选择但不初始化时不会启动 SysTick，不过强 SysTick_Handler 已被向量表引用。关闭时不编译时基、不定义强 Handler，保持 SDK 默认弱入口，不把该模式称作周期唤醒。此选项与旧 CONFIG_SYS_TIMER 软件定时器不是同一功能。

模板的 board_bsp.c/h（旧 v1 为 board.c/.h） 仍只在新建时播种；已建标准工程若启用时基，应手工比较并合入共享 clock 绑定、board_time_init() 与唯一 SysTick_Handler，然后更新 main 的显式调用，不覆盖用户已有板级/业务文件。APP/Bootloader 启动交接暂未验收，不开放本选项。

### CAN / CanIf 手工配置合同

本阶段只开放标准独立工程的选源、SDK 句柄绑定和已有 Classic CAN / CanIf API；不启用 managed 控制、不生成通信表或报文、不改变原有驱动。选中一路或多路 CAN 时可以显式调用 `board_can_bind()`：共用板级 clock 句柄绑定函数，并按 SDK Mcu_Init 的实际 CAN instance/RAM block 数 (0:3、1:2、2:1、3:1) 绑定已选控制器对象。该调用不配置位时序、引脚、收发器或邮箱；不启动控制器、不发送报文。裸 CAN 驱动本身没有时基或 GPIO 公共层链接依赖。

产品必须先按实际电路完成物理引脚复用、收发器初始安全状态与模式策略；选用 GPIO 公共层时，实际 GPIO 描述由板级 C 按电气要求手工登记。不得从控制器号猜引脚或收发器。产品自行检查 `canN.init(&cfg)` 返回 `CAN_INIT_OK`、硬件滤波与 `canN.status()`，再开放所需通信功能。即使 status 成功也不是物理总线健康或实际传输的证明。

CanIf 明确依赖 CONFIG_MOD_TIME 与任意至少一路 CAN（不限定 CAN0），未满足时拒绝配置，不静默取消选项。先调用 board_time_init()，再执行手工 CAN 硬件/板级启动；静态分配 canif_channel_t、canif_route_t；产品调用 canif_init() 核对返回值。前台自行按已有接口执行 canif_status_run()/canif_rx_run()/canif_tx_run()。路由未匹配不要自动向外发送，硬件侧仅在产品明确控制后使用。每路软件队列的 Kconfig 默认长度 32 RX/16 TX 固定为本阶段工程基线（与硬件邮箱数量不同），不能通过 GUI 或手工修改为非默认值；两宏无条件保留数值，未选择 CanIf 时无本模块的队列实例或源码。下一阶段如开放参数值，仍由 Kconfig 唯一拥有，不在 DBC 配置复制。

已有标准工程刷新不覆盖用户 board_bsp.c/h（旧 v1 为 board.c/.h）；新增 CAN 选项时需对照种子手工合入板级宏、共享 clock 绑定和 board_can_bind()，再接入产品的明确启动与前台调用。P2 已将 can_dbc_tools 的标准产物清单接入显式 DBC 选项；P3 才做正式控制器和硬件路由配置生成。纯 CAN/CanIf 仍可手写 C 独立构建，不需要 DBC 生成目录。v2/v3 APP/Bootloader 固定 CAN0，暂不开放额外 CAN 通道、CanIf 或 DBC。

## 板级引脚配置

引脚目录来自 [CVM0146 引脚表](doc/cvm0146_pinmux.xlsx)，已按原文转为 [pins.json](catalog/cvm0146/pins.json)：LQFP-144 封装 144 个引脚，含 A 列物理序号、引脚名、DEFAULT 与 ALT0~ALT7 复用功能，保留 `*`、`ˉ`、`ANA_` 与 `CMP0_RRT` 等原始写法。

在窗口选择“板级引脚”，可按 **A 列序号**或 **PTA → PTE 端口顺序**排布；点击引脚后选择复用功能、可选逻辑名与初始电平，再执行以下任一操作：

- 点击“加入配置”后“写入 config/board.json”，切回“已有工程”预览并刷新，生成 `generated/board/board_pins_cfg.h`（例如 `#define BOARD_PIN_CAN0_TX "PTE5"`）。清空引脚并刷新时，该头文件与生成清单同步移除。
- 点击“复制宏定义”或“复制表格”，直接取走文本贴到板级代码中，不必写入工程配置。

工具按目录核对引脚序号、名称、可选复用功能和重复占用（同引脚、同复用功能或同逻辑名冲突）。生成的头文件只提供「逻辑名 → 物理引脚」绑定，不改写硬件复用寄存器、方向或电气初态；实际板子接线与本表一致性仍需硬件核对。

## 与 can_dbc_tools 的职责边界

两个工具窗口各自独立启动。prj 刷新仅通过当前 Python 解释器调用 CAN 工具的只读 manifest CLI，不打开另一个 GUI、不替用户生成通信代码。本工具只管工程骨架与文件归属；CAN 协议、DBC、信号与 RTE、控制器参数与邮箱预算，以及 `generated/can` 下的全部生成物归 [can_dbc_tools](../can_dbc_tools/README.md) 所有。

标准独立工程可以先只选所需裸 CAN、时基和 CanIf，创建工程；需要生成通信绑定时，在 `project/<工程名>/config/can/can.json` 中写 `output: "../../generated/can"`、`hardware_profile: "standard"`，DBC 和可选具名信号模型/绑定放在本产品目录。运行：

~~~
python -B tools/can_dbc_tools generate project/<工程名>/config/can/can.json
~~~

之后在现有工程开启 CONFIG_DBC（依赖 CanIf）再刷新。该选项登记已有 DbcComm 的三个 C 文件和头路径。没有 can.json、未生成、过期或所需物理通道未选择时输出明确错误；新建时先创建 raw 工程，不能直接选 DBC 生成空工程。关闭 CONFIG_DBC 时不包含生成通信文件，即便磁盘仍有上次配置/C/H；纯 CAN/CanIf 不需要安装 cantools。显式启用后若缺少 Python 依赖，按 CAN 工具的 requirements.txt 安装在同一解释器中。

prj 只在已开启 DBC 时执行 CAN 工具的 manifest 检查，读取同批权威文件列表、目录、摘要以及 required channels，校验当前产物，精确加入 generated/can/ 等实际生成路径分组（旧版 CAN & RTE）。不扫描 .c 作为编译入口；无关手写 C 保留且不会编译；不接受任何未列出的生成目录内 .h（包括子目录头遮蔽）。若预览与实际刷新间 CAN 清单或输入改变，必须重新预览。标准→legacy 切换后拒绝使用旧标准 manifest。CAN 工具全权管理 generated/can，prj 不修复或删除。两工具生成与 Keil 构建应串行。

当前仍由产品手写 CAN 物理 pinmux、收发器、控制器配置、滤波和静态 CanIf routes，并调用 DbcComm/RTE 接口。此处仅完成生成产物和构建装配，P3 再完成标准硬件/路由生成。独立标准工程之外的旧产品、APP/Bootloader 不参与 P2 配置变更。

~~~powershell
py -3.12 -B -m unittest discover -s tools/prj/tests
py -3.12 -B tools/prj/tests/window_smoke.py
~~~

两个测试仅写入临时工程。第二个测试使用真实 WebView2 窗口，自动新建并刷新。依赖为 Python 3.12 的 `pywebview==6.2.1` 与 `kconfiglib==14.1.0`。板级引脚、外设参数与 CAN DBC 联动尚未开放。

## Paired v4

APP 与 Bootloader 新建默认 v4；两角色板级 GPIO、CAN0 传输及介质读取各归自身 board/，源文件由 project.json 显式登记，刷新不覆盖手写实现。旧 v2/v3 成对工程仍可刷新，Standalone 维持 v3。v4 离线配对采用 schema 2，各角色私有板文件记录独立哈希，比较共享协议、CAN0 ID/baud 和 handoff/version 布局，不混配 schema 1 旧产物。
