# UFM 产品工程组织与生成规范

**V1.1 · 2026-12-30 · binbina · PRJ v4 配套板级独立（正式离线验收通过）**

## 1. 适用范围与分工

本规范定义 UFM 产品工程的统一目录、文件命名、读写归属、工程生成、构建及产物隔离规则，适用于 CVM0146 / Keil AC6 的三种工程角色：

| 角色 | 用途 | 业务目录 |
|---|---|---|
| Standalone | 不区分 APP 与 Bootloader 的独立运行产品 | `app/` |
| APP | 具有独立 Bootloader 的应用程序 | `app/` |
| Bootloader | 独立启动及升级程序 | `bootloader/` |

三种角色使用同一工程组织规则，只在业务目录、链接布局和构建后产物上保留必要差异。当前默认裸机，不因目录统一而引入 RTOS、通用设备管理器或新的运行层。

- [编码规范](coding.md)：C/H 命名、可读性、注释与实现规则。
- [文档写作规范](docs.md)：设计及交付文档组织。
- [Keil 构建前后处理规范](Keil构建前后处理规范.md)：版本生成、编译后处理及镜像放行。
- [PRJ 与 DBC 工具协同设计](../03-框架设计/配置与生成/PRJ-DBC-工程与通信配置工具协同设计.md)：配置和生成职责。

本规范为已确认的**工程目录合同**。自本次设计决定起，`project/app` 与 `project/bootloader` 是 UFM 唯一正式交付与回归基线。Standalone 仍是通用工程角色与模板能力，但历史 EVB、TurnLamp、EVB Body Demo 不再承担新功能交付、编译或板测验收；不要求立即删除历史源码、模板与记录。PRJ v4 正式配套工程已完成各自板级独立、真实 AC6 构建和离线配套验收。不把历史验收路径改写成新路径。

## 2. 标准目录结构

### 2.1 APP 与 Standalone

```text
project/<name>/                  # 工程根；如 app、turn_lamp
├── <name>.uvprojx               # Keil 工程
├── project.json                 # 工程身份、配置引用、源码登记
├── README.md                    # 工程使用、构建与入口说明
├── .gitignore
├── board/
│   ├── board_bsp.c/h            # 板级初始化、启动资源绑定
│   ├── board_cfg.c/h            # 私有引脚、板级参数（配套工程）
│   └── board_can.c/h            # 私有 CAN 硬件与链路接入（配套工程）
├── config/
│   ├── project.config           # 有效 Kconfig 输入
│   ├── board.json               # 板级资源描述
│   └── can/                     # 启用通信配置时才创建
│       ├── can.json
│       ├── *.dbc
│       ├── signals.json         # 按需要
│       └── bindings.json        # 按需要
├── generated/
│   ├── ulp/config.h             # PRJ 生成的配置头
│   ├── prj/manifest.json        # PRJ 管理的清单
│   ├── board/                   # 按需生成板级参数
│   └── can/                     # DBC 工具生成的通信 C/H 与清单
├── link/
│   └── <name>.sct                # 本角色的链接布局
├── build/
│   ├── obj/                     # 原始编译产物、版本头、日志
│   └── artifact/                # 后处理交付文件、验证清单
├── app/
│   ├── main.c                   # 唯一产品入口
│   ├── diag/                    # 产品诊断服务与业务绑定（按需）
│   │   ├── app_diag.c
│   │   └── app_diag.h
│   └── <module>/                # 其他实际产品功能（按需）
└── tests/                       # 产品专属测试（有测试时创建）
```

新建 Standalone 工程同样使用 `app/` 保存应用代码，可按实际需要选用更少的板级文件；历史独立产品保持原状，不作为本阶段回归或迁移任务。只有真实模块需要，才创建其子目录。

### 2.2 Bootloader

```text
project/bootloader/
├── bootloader.uvprojx
├── project.json
├── README.md
├── .gitignore
├── board/
│   ├── board_bsp.c
│   ├── board_bsp.h
│   ├── board_cfg.c/h            # Bootloader 自有引脚和板级参数
│   ├── board_can.c/h            # Bootloader 自有 CAN 硬件与链路接入
│   ├── boot_target.c            # 可保留的专用板级实现
│   └── boot_target.h
├── config/
│   ├── project.config
│   └── board.json
├── generated/
│   ├── ulp/config.h
│   └── prj/manifest.json
├── link/
│   └── bootloader.sct
├── build/
│   ├── obj/                     # Boot 编译输出
│   └── artifact/
│       ├── bootloader.srec
│       ├── bootloader.bin
│       ├── manifest.json
│       └── flash_driver.srec    # 独立 Flash Driver 实现后才生成
├── bootloader/
│   ├── main.c
│   ├── diag/
│   │   ├── boot_diag.c
│   │   └── boot_diag.h
│   └── upgrade/
│       ├── boot_protocol.c/h
│       ├── boot_image.c/h
│       └── boot_timing.h
└── tests/                       # 按需要
```

`c/h` 为示意缩写，实际为两个文件。所有文件名均采用小写 snake_case；已有明确协议命名或第三方文件不做机械改名。

Flash Driver 是独立构建、独立校验的交付物，不能用 Bootloader 的 SREC 改名代替。需要专用源码和链接配置时按其实际职责单独登记；现有已验证的内部 Flash 实现继续使用，不因本规范新增外部可执行 Driver。当前独立 `flash_driver.srec` 尚未实现。

## 3. 目录与文件所有权

| 规则 | 做法 | 违规判据 |
|---|---|---|
| DIR-01 工程根清晰 | 根目录只保留工程入口、清单、README、忽略规则、实际必需的构建入口 | 根目录零散放置业务 C/H、SCT 或编译文件 |
| DIR-02 板级单独维护 | APP 与 Bootloader 各自拥有 `board_bsp.c/h`、`board_cfg.c/h`、`board_can.c/h`；仅按需增加具体设备文件 | 正式工程引用另一产品或旧 `src/boards/` 板级实现；业务直接复制硬件初始化；多个模块重复初始化同一资源 |
| DIR-03 配置是输入 | `config/` 保存经评审的产品配置与 DBC | 手写业务和构建二进制混入配置目录 |
| DIR-04 生成物单一所有者 | `generated/` 只放配置工具受管结果；按生成域分目录 | 手写文件混入生成器目录，或两个工具写同一路径 |
| DIR-05 链接布局集中 | 全部 SCT 放 `link/`，按有效工程角色登记 | SCT 散落根目录或依赖另一产品的 SCT |
| DIR-06 业务模块就近组织 | APP/Standalone 用 `app/`，Boot 用 `bootloader/`；C/H 放同一模块 | 公共协议栈或 SDK 被复制进产品目录 |
| DIR-07 构建目录可丢弃 | `build/obj/`、`build/artifact/` 全部可重新生成 | 工程源码、正式配置或人工文档依赖 build 中唯一副本 |
| DIR-08 测试独立 | 产品专属测试放 `tests/`；公共测试仍留框架测试目录 | Host 假实现、历史协议夹具进入正式目标 |
| DIR-09 不预建空模块 | 有真实功能或文件需求才创建子目录 | 为未来功能空建十余个目录、空 C/H 或占位接口 |
| DIR-10 公共边界不变 | 复用 `src/` 中实际选择的 CPU、SDK、驱动、协议栈与基础服务；产品板级源由各自工程所有 | APP/Boot 依赖对方私有 C/H、旧 `src/boards/` 或编译目录；为共享而复制 UDS/ISO-TP 或 SDK |

### 3.1 手写业务文件的组织

```text
app/main.c
    ├── board/          板级准备与资源绑定
    │   ├── board_bsp   启动顺序
    │   ├── board_cfg   引脚和配置
    │   └── board_can   CAN 硬件接入
    ├── app/diag        产品诊断接入与权限策略（若需要）
    ├── app/<module>    产品功能、状态及周期调用
    └── UFM 公共模块    由配置与工程清单装配
```

- 每个文件有明确模块责任，相关 C/H 就近放置，不按文件后缀另建整个 `include/` 树。
- `main.c` 负责启动顺序及前台调度入口，不承担所有业务细节。
- `board_bsp.c/h` 组织角色各自的板级初始化；`board_cfg.c/h` 保存本工程实际引脚、极性、复用及板级参数，`board_can.c/h` 负责 CAN0 控制器/收发器启动与诊断链路硬件绑定。不在板级模块决定 UDS 权限、升级事务或输出业务策略。
- 两角色可由 PRJ 共用板级模板播种同类文件，但播种后由各自工程独立维护，刷新不覆盖手写板级 C/H。不同启动顺序、引脚需求和传输失败语义应直接表述，不为避免少量板级代码重复而增加运行时跨产品依赖或通用设备基类。
- `app/diag/` 和 `bootloader/diag/` 保存角色专属诊断业务；UDS、ISO-TP 等共同实现从 UFM 公共模块引入，仅保留各角色需要的配置与绑定。
- 新增业务模块前先判断是否已有可复用实现，不为统一目录额外增加一层转发函数。

### 3.2 生成物与输入的对应关系

| 权威输入 | 所有者 | 生成位置 |
|---|---|---|
| `project.json`、`config/project.config` | PRJ / 工程开发者 | `generated/ulp/config.h`、`generated/prj/manifest.json` |
| `config/board.json` | PRJ 板级配置 | `generated/board/`（按实际能力） |
| `config/can/can.json`、DBC、信号/绑定 JSON | can_dbc_tools | `generated/can/`（含其权威 manifest） |
| 平台/模块目录、工程角色、链接布局 | PRJ | `link/*.sct`、`<name>.uvprojx` |
| 当前源版本及构建时间 | 统一 Before Build 脚本 | `build/obj/version.h` |
| 已成功编译的镜像及实际构建证据 | 统一 After Build 脚本 | `build/artifact/` |

`config.h` 属于生成配置，不与 `version.h` 混放。CAN 线格式和业务映射由 CAN 工具管理，板级物理接线与模块启用权仍属于 PRJ；同一设置不得在两个工具内独立维护。两工具之间传递清单和能力，不交换写权限。

## 4. 工程生成与刷新规范

```mermaid
flowchart TD
    A["选择工程名称、角色、板卡"] --> B["PRJ 求解 Kconfig / 板级资源"]
    B --> C{"是否启用 DBC 生成"}
    C -->|是| D["CAN 工具生成并校验通信清单"]
    C -->|否| E["装配实际选中的模块"]
    D --> E
    E --> F["生成标准目录、配置产物、SCT、Keil 工程"]
    F --> G["Keil Before Build -> AC6 -> After Build"]
    G --> H["build/obj + build/artifact"]
```

| 规则 | 做法 | 违规判据 |
|---|---|---|
| GEN-01 单一入口 | `project.json` 保存身份、角色/模板版本、配置引用、手写 sources/include_dirs | 手工独立维护两份工程选源或 include 配置 |
| GEN-02 按需选择模块 | 依据有效 Kconfig 和模块清单生成源码、宏、头文件目录和 Keil 分组 | 递归扫描所有框架源码或因目录存在自动启用模块 |
| GEN-03 精确装配通信 | 仅消费已校验的 CAN 清单；未启用时不编译旧 CAN 生成物 | 过期/缺失清单或陌生生成 C/H 被静默编译 |
| GEN-04 新建与刷新分离 | 新建从模板播种私有板级与业务；刷新更新明确归属的生成物，保留手写文件与人工 README | 刷新覆盖 board、app、bootloader、tests 中用户已有源码；直接编译模板中的板级文件 |
| GEN-05 路径可迁移 | 使用工程相对路径或仓库相对路径；解析、去重、校验目录边界 | 工程文件包含某台 PC 的绝对路径，或引用兄弟产品私有文件 |
| GEN-06 失败不发布 | 新建/刷新先校验，更新受管清单；失败保留旧的完整文件集或明确标记不可用 | 半更新工程仍被当作本次生成成功 |
| GEN-07 角色不混杂 | APP、Bootloader、Standalone 各使用一个默认正式目标；额外变体仅在实际需求时配置 | APP 链接 Boot 入口，或正式目标编入 Host 测试代码 |
| GEN-08 模板可演进 | 三模板共用目录规则及公共构建入口，维护明确模板版本 | 为三角色复制维护同一套生成脚本、目录逻辑 |

### 4.1 Keil 工程分组：按模块真实路径组织

Keil GroupName 用于源码浏览和定位，采用**源码相对路径名称**，而不是把整层合并为 Application、UFM Drivers、UFM Core、UFM Middleware 等大组。以启用了相应模块的 APP 工程为例：

```text
<name>.uvprojx
├── src/cpu/cvm0146/             # 启动、CMSIS、已选原厂 SDK
├── board/                      # 产品板级 BSP
├── src/drivers/gpio/
├── src/drivers/uart/
├── src/drivers/adc/
├── src/drivers/spi/
├── src/drivers/can/
├── src/drivers/can_trcv/
├── src/drivers/flash/
├── src/drivers/wdg/
├── src/mid/canif/
├── src/mid/can_sm/
├── src/mid/can_nm/
├── src/mid/com_m/
├── src/mid/dbc/
├── src/mid/isotp/
├── src/mid/uds/
├── src/mid/nvm/
├── src/lib/uv5/
├── src/lib/common/
├── src/lib/sys/
├── src/lib/shell/
├── generated/board/
├── generated/can/
├── generated/can/rte/           # 如本产品使用且存在
├── app/diag/
├── app/<module>/
└── app/main.c
```

上图是分组命名示例，不是要求编入全部模块。当前仓库实际目录名为 `src/drivers/`（复数）、`src/mid/can_sm/`、`src/mid/can_nm/`、`src/mid/com_m/`，故直接使用这些路径，不因 Keil 分组调整而重命名仓库目录。

Bootloader 共用 CPU、板级、驱动、中间件和库的同一分组规则，只将其手写业务分组替换为 `bootloader/diag/`、`bootloader/upgrade/` 和 `bootloader/main.c`。Standalone 使用 `app/diag/`、`app/<module>/` 和 `app/main.c`。纯诊断或精简工程无需出现未启用的通信、存储、Shell 等组。

| 规则 | 做法 | 违规判据 |
|---|---|---|
| GROUP-01 路径可定位 | 仓库公共模块用仓库相对路径，产品私有模块用工程相对路径，统一用 `/` | 分组名与实际源码职责或所在模块不一致 |
| GROUP-02 CPU 集中 | `src/cpu/cvm0146/` 只容纳本平台实际需要的启动、CMSIS 和 SDK 文件 | MCU 外设适配、产品 BSP 混入 CPU 组 |
| GROUP-03 板级独立 | 正式 APP/Bootloader 的 BSP、配置、CAN 硬件接入归入各自 `board/`；旧产品可保持历史分组 | 通用驱动与板级代码混入同一组；正式工程引入旧 `src/boards/...` 组或兄弟产品板级组 |
| GROUP-04 每驱动一个组 | GPIO、UART、ADC、SPI、CAN、Flash、WDG 等分别对应真实目录 | 全部驱动归入 UFM Drivers 大组，或每个 C 文件机械新建一组 |
| GROUP-05 每中间件一个组 | CanIf、CanSM、CanNm、ComM、ISO-TP、UDS、NVM 等按公共模块分别归组 | 全部协议与基础服务归入一个大组 |
| GROUP-06 库分别展示 | uv5、common、sys、shell 等按实际选源独立分组 | 因库目录存在引入整个库 |
| GROUP-07 生成物独立 | 按 `generated/board/`、`generated/can/` 等所有者路径展示；RTE 有实际子模块时单独分组 | 生成通信源码混入手写应用组 |
| GROUP-08 业务就近展示 | 按 `app/diag/`、`app/<module>/` 等真实模块分组；唯一 main.c 单独列出 | 产品源码全部堆积在 Application 组，或 Boot 业务误归入 APP |
| GROUP-09 选源不受展示影响 | 从同一编译计划生成 FilePath、IncludePath 和 GroupName；每个实际编译单元只出现一次 | 为了显示目录而递归加入未选择的 C/ASM，或重复编译同一文件 |
| GROUP-10 稳定顺序与粒度 | CPU → Board → Drivers → Middleware → Libraries → Generated → 产品业务 → main；每层模块顺序确定，跳过空组 | 同配置重复刷新时分组随机重排，或为每个内部子目录无意义拆组 |

对内部含多个实现子目录的公共模块（例如 UDS 的 stack/user），优先维持模块组 `src/mid/uds/`，只有实际阅读困难时才在模块边界内增加子组。相关头文件若为 Keil 浏览登记，保持原路径且不作为编译单元；不额外全量扫描，也不改变实际 Include 搜索顺序。

**示例**：产品启用 GPIO、CAN 和 CanIf 时，原厂 pins/clock/CAN SDK 的必要依赖仍出现在 CPU 组，GPIO 与 CAN 适配分别在各自 driver 组，CanIf 在独立 middleware 组。三者不重复登记同一个 SDK 源文件。关闭 CanIf 后，其专属组、编译单元及非共享头目录随有效模块选择退出。Keil 分组只改善阅读体验，不改变驱动组织、代码调用、链接布局或者硬件行为。

工程正常使用顺序：新建工程 → 编辑配置与业务 → 按需要运行对应配置工具 → PRJ 预览/刷新 → Keil 编译 → 检查产物。打开工程不触发烧录；生成配置工具不自动刷写实板。

## 5. 构建及产物组织

### 5.1 两个输出目录

```text
build/
├── obj/                      # Before Build 及 AC6 写入
│   ├── version.h
│   ├── <name>.axf
│   ├── <name>.hex
│   ├── <name>.map
│   ├── *.o / *.d / *.lst
│   └── 编译日志
└── artifact/                 # After Build 写入
    ├── app.srec / bootloader.srec  # 对应角色固定名称
    ├── app.bin / bootloader.bin    # 对应角色固定名称
    ├── manifest.json          # 同批产物身份与摘要
    └── verification.json      # 对本批实际编译与产物的核查结果
```

同一工程默认只有一个正式目标，直接使用上述两个目录，不重复嵌套 `obj/app/artifact/`。若确需同一工程多个目标/构建变体，在这两个目录内部按唯一 target 名隔离，禁止互相覆盖。具体文件格式和验证项沿用《Keil 构建前后处理规范》。

### 5.2 角色差异

| 角色 | 原始输出 | 后处理输出 |
|---|---|---|
| Standalone | AXF、HEX、MAP 等 | 实际链接输出核查 `verification.json`；不强制 SREC/BIN |
| APP | AXF、HEX、MAP 等 | `app.srec`、`app.bin`、`manifest.json`、`verification.json` |
| Bootloader | AXF、HEX、MAP 等 | `bootloader.srec`、`bootloader.bin`、`manifest.json`、`verification.json`；独立 Flash Driver SREC（能力具备后） |

配套工程的发布文件名由角色确定，不随工程名变化；AXF、HEX、MAP 等原始输出仍以实际工程名命名。清单中的固定名称、角色及校验合同与现有上位机保持一致。

统一 Before Build/Rebuild 使用仓库已存在的版本与一致性检查入口，将生成版本头写入本工程 obj。统一 After Build/Rebuild 从本次实际编译输出读取数据并按角色执行脚本。使用共享脚本和明确参数，不在每个产品复制脚本。

| 规则 | 做法 | 违规判据 |
|---|---|---|
| BUILD-01 输出完全隔离 | Keil OutputDirectory 和 ListingPath 指向本工程 `build/obj/` | 编译产物、依赖或日志落到代码目录 |
| BUILD-02 后处理不回写输入 | After Build 只发布 `build/artifact/` 下结果 | 覆盖原始 AXF/HEX、配置或业务源码 |
| BUILD-03 真实批次一致 | 编译和后处理成功后才产生有效清单；失败不放行旧产物 | 仅凭文件存在就判定编译/后处理成功 |
| BUILD-04 版本不串扰 | 每个工程拥有独立版本头、编译输出与构建记录 | APP 构建覆盖 Boot 版本头，或借用兄弟工程产物 |
| BUILD-05 Git 保持干净 | 每个产品忽略整个 `/build/`、个人 IDE 文件、设备日志 | 编译生成文件或现场抓包进入提交 |

建议产品级忽略规则：

```gitignore
/build/
*.uvoptx
*.uvguix.*
JLinkLog.txt
JLinkSettings.ini
```

`generated/` 是可审查的配置器输出，不等于编译临时文件；按现有 UFM 版本管理策略，正式配置与受管生成结果一起提交。Keil 工程、SCT、配置输入以及手写 C/H 应可追溯。历史工程迁移完成前保留旧输出目录的忽略规则，避免无意提交。迁移已有工程时，除受管 `uvprojx` 外，还应核对个人 `uvoptx` 中的输出路径字段（尤其 ListingPath）；旧路径可能覆盖工程文件的设置。先备份，再只修改需要迁移的字段，保留用户原有调试及界面设置。不得将个人 IDE 文件纳入 Git，也不得复制旧 MAP 等产物绕过 After Build 门禁。

## 6. 当前工程对照与迁移计划

PRJ v4 板级独立的验收范围仅限正式 APP/Bootloader。两工程已将原共享 BSP 的必要硬件实例移入各自 `board/`，保留既有初始化顺序和物理链路语义，移除角色未用的历史产品逻辑。新建时由 PRJ 模板播种，刷新只装配各自源文件。正式配套工程不相互引用，也不再依赖旧 `src/boards/`；旧 v3 及历史产品保留兼容能力，不列为本轮交付回归项。详见 [BSP APP/Bootloader 分离设计与验收](../07-评审与验证/BSP-APP-Bootloader分离设计与验收.md)。

此前，APP/Bootloader 已由 PRJ v2 正式迁移至 v3。两角色真实 AC6 构建均为 0 错误、0 警告，刷新无变更，离线配对和原上位机 APP 清单解析通过。新建 Standalone v3 模板已在隔离工程完成真实 AC6 构建。现有 EVB、TurnLamp、EVB Body Demo 等旧产品不参与本次整改。

以下保留迁移前后的位置对照，便于追溯；旧产品行仅是未来迁移参考。

| v2 / 旧产品位置 | v3 目标位置 | 变更目的 |
|---|---|---|
| `project/app/src/main.c` | `project/app/app/main.c` | 产品入口明确归属 |
| `project/app/src/diag/` | `project/app/app/diag/` | 业务诊断模块就近组织 |
| `project/bootloader/src/main.c` | `project/bootloader/bootloader/main.c` | Boot 业务目录独立 |
| `project/bootloader/src/diag/`、`src/upgrade/` | `project/bootloader/bootloader/diag/`、`bootloader/upgrade/` | 同类职责统一 |
| `board/boot_version_target.c`、`board/boot_target.c/h` | `board/` | 保留实际板级实现，明确 BSP 入口 |
| `linker/*.sct` | `link/*.sct` | 链接文件统一归档 |
| `obj/<role>/` | `build/obj/` | 编译输出统一 |
| `obj/<role>/artifact/` | `build/artifact/` | 后处理与编译输出分开 |
| `project/evb_body_demo/` 根目录业务 C/H | `board/` 与 `app/` | 按实际职责归类，不强行合并模块 |

迁移顺序：

1. **规范与模板：** 对齐三角色目录、模板版本和 PRJ 文件所有权，先用独立候选工程生成。
2. **工具与构建：** 同步更新 project.json、源码登记、Include、SCT、Keil XML、Before/After Build、验证工具、清单及忽略规则。
3. **产品迁移：** 本次仅 APP 与 Bootloader 作为配套工程核查；旧独立产品待后续明确安排才逐个迁移。保留用户已有源码和原验收证据。
4. **回归放行：** 目录与构建验证通过后，再安排有变化风险的板测。旧工程不因规范发布自动移动或删除。

本次目录规范不重新设计已验证的 Boot/APP 升级流程，不调整 SDK/reg，不把 Flash Driver 待办混入路径迁移。

### 6.1 仓库真实样本

| 样本 | 判定 |
|---|---|
| `project/app/project.json` | v4 正式：显式登记 `app/`、`board/` 的手写源码与 Include；保留 APP 用户调试下载设置 |
| `project/bootloader/project.json` | v4 正式：诊断、升级、板级文件分别登记；保留事务模块边界 |
| `tools/prj/project.py`、`tools/prj/keil.py` | v4 正式：按实际选源生成模块路径分组、链接文件和构建入口；不扫描扩充源文件 |
| `project/app/app.uvprojx`、`project/bootloader/bootloader.uvprojx` | v4 正式：单目标、`link/`、`build/obj/`；Before/After Build 统一入口，选源和 Include 无旧共享板级路径 |
| `project/evb_body_demo/main.c` | 旧产品原路径保留，后续独立迁移时再调整 |

## 7. 评审与验收清单

| 验收项 | 通过标准 |
|---|---|
| 正式配套生成 | 新建 APP、Bootloader 两类候选项目，目录与本规范一致，无无效空模块；历史独立产品不要求回归 |
| 刷新 | 刷新后受管配置和清单一致，手写 C/H 与 README 内容保持不变 |
| 源码装配 | 实际 Keil 源文件、宏、Include、SCT 均存在且与配置一致；配套工程各自板级归属，无旧 `src/boards/` 和兄弟产品依赖 |
| Keil 分组 | 按真实模块路径分别显示，顺序稳定；禁用模块不出现空组，每个编译单元只登记一次 |
| 构建 | 本次 AC6 编译、链接和必要后处理成功，两个输出目录职责正确 |
| 配套检查 | APP/Boot 的既有布局、角色及实际编译的物理通信契约一致；分别记录私有 BSP 的真实编译输入，不要求两角色私有源码逐字节相同 |
| 行为回归 | 纯路径变化先验证目标构建、镜像及既有测试；仅确有硬件相关风险时安排必要板测 |
| 文件管理 | 检查 Git 状态，无 build、IDE 个人配置或原始设备日志进入提交 |
| 文档 | 工程 README、相关规范路径和工具说明同步；历史验证记录保持原样 |

**一票否决：** 覆盖手写文件、混合新旧编译产物、静默使用旧生成配置、APP/Boot 相互引用私有业务或板级代码、正式工程引用旧共享板级、SDK/reg 非授权修改，或改变已验证行为却没有独立复核。

**证据边界：** PRJ v4 正式 APP 40,800 B（ID 828865CE）、Bootloader 46,392 B（ID F9B31ECF），两角色 AC6 均 0 错误、0 警告。64/70 份实际编译依赖无旧共享 BSP 路径，刷新均无变更；source_identity、schema 2 配套检查及现有上位机预检通过，旧新配对清单混用被拒绝。正式镜像相对最终候选仅固定版本记录区有差异（APP 36 B、Boot 35 B）。正式 v4 已补充一次独立台架真实 CAN 升级：旧 U6 APP 发起，新 v4 Bootloader 完成编程并启动 v4 APP（1/1，实板有界读回及提交元数据一致，无新增 ECC）。不证明新 v4 APP 主动发起、长期压力、量产或全片读回。具体证据见[专项设计与验收](../07-评审与验证/BSP-APP-Bootloader分离设计与验收.md)。独立 Flash Driver 仍未实现。
