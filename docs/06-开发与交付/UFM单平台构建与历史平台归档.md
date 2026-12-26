# UFM 单平台构建与历史平台归档

**S2 · 2026-12-25 · 构建入口设计与使用说明。** 当前源码已按本设计收口；现场软件/目标验收与洁净公开候选实际复验分列于 [S0–S2 验收](../07-评审与验证/平台收缩验收/S0-S2-CVM0146单平台验收.md)，公开候选未新增实板结果。本篇维护构建机制及使用说明。

## 1. 本期交付范围

目标工程只支持 **CVM0146 / Cortex-M4 / Keil MDK UV5 / ARM Compiler 6**。UFM 自有 C 使用 C99，现有启动 ASM 及原厂 SDK/reg 不变。Host/SIL 使用 GCC 或 Clang（及 Python），它是验证环境，不是第二种目标 MCU 或目标工具链。

GNU Make 收集目标源码、宏、头文件并生成 Keil 工程；真正的目标编译和链接由 armclang/armlink 完成。本次不引入 SCons、CMake 或通用平台管理层，不修改 C 接口、驱动、应用策略、DBC 生成算法及原厂代码。

| 预置 | 入口 | 用途 |
|---|---|---|
| `configs/cvm0146.config` | `src/tasks/cvm0146_evb/` | 默认 EVB |
| `configs/turn_lamp.config` | `project/turn_lamp/` | 独立小型产品 |
| `configs/evb_body_demo.config` | `project/evb_body_demo/` | 普通 Body Demo |
| `configs/evb_body_demo_managed.config` | 同一 Body Demo | A1 受管直通试验 |
| `configs/evb_body_demo_cold_probe.config` | 同一 Body Demo | A2 冷启动专项 |

后两个预置是试验变体，不是额外产品 task。旧平台已于 2026-12-26 移出当前工程，见第 5 节。前文 S2 结论只描述当时的构建入口。

## 2. 正常构建：一次完整走查

在独立工程副本中使用 Python 3（带 lxml）、GNU Make、POSIX shell 和 Keil MDK/ARM Compiler 6；使用已安装的 CVM0146 Device Pack。若需图形配置，再使用仓库 tkconfig/Tk。若隔离副本中残留被忽略的旧工具缓存（例如名为 tkparse.exe 的旧 ELF），先在该副本执行一次 `make PYTHON=python xconfig_clean`，再运行 xconfig，让当前主机重编配置解析器；此操作仅清理配置工具和临时脚本，不改变目标源码。Windows 可通过 Git Bash 与 mingw32-make 执行 Make 命令，按本机安装位置指定 `SHELL`，必要时使用 `MSYS2_ARG_CONV_EXCL=*`；Make 中默认 `TOP_DIR` 为 `CURDIR`。

以默认 EVB (`configs/cvm0146.config`) 为例，在副本根目录依次运行：

```sh
python scripts/prj.py cfg cvm0146.config
python scripts/tkconfig/cfgc.py .config autoconfig.h
python scripts/prj.py check .config
make PYTHON=python prj
```

1. `cfg` 选择唯一同名预置，校验平台和任务，再复制到 `.config`，写入选中的 `make.env` 路径并移除旧 `autoconfig.h`。
2. `cfgc.py` 从确定的配置值生成 `autoconfig.h`。EVB 选中 `CONFIG_CORE_CM4=y`、`CONFIG_CPU_CVM0146=y`、`CONFIG_UV5=y`、`CONFIG_TASK_CVM0146_EVB=y`；当前预置为 16 MHz HSE、32 768 Hz LSE、120 MHz core。
3. `check` 校验 .config、生成头与现有产品依赖。根 `make prj` 再执行同一入口检查。
4. Make 使用 CVM0146-UV5 模板，按产品配置递归收集源码与头文件，生成 `build/project.uvprojx`、`build/ulp/config.h`、`build/CVM0146_flash.sct`。
5. 在 Keil 打开 `build/project.uvprojx`。模板 Device 为 CVM0146、Cpu 包含 Cortex-M4、`uAC6=1`，实际选中的编译器为 ARMCLANG 6.x。目标链接使用上述 scatter 文件。执行目标构建，保存编译日志及真实 AXF、HEX、MAP（通常在 `build/obj/`）。
6. 独立 TurnLamp 与 Body Demo 同样先选择各自预置并完成 `make prj`，再分别运行 `python project/turn_lamp/refresh_keil.py build` 或 `python project/evb_body_demo/refresh_keil.py build`，由脚本生成本产品工程和 `generated/ulp/config.h`，最后用 Keil 构建对应产品。

正常输入和产物的关系：

```text
configs/cvm0146.config
  │ cfg: 平台、任务校验
  ├── .config ────────────────────────┐
  └── make.env（选中预置路径）         │
          │ cfgc 或 xconfig            │
          ▼                             │
   autoconfig.h ────────────────────────┤
                                        ▼
   make prj → detect_config → prj.py check + template check
                │
                ├── src/Makefile → CPU / 板级 / 公共模块 / EVB
                ├── project/<产品>/Makefile（独立产品）
                └── templates/cvm0146-uv5/
                        │
                        ▼
              build/project.uvprojx
              build/ulp/config.h
              build/CVM0146_flash.sct
                        │
                        ▼
                  Keil / ARMCLANG 6
                        │
                     HEX / AXF / MAP
```

生成工程不是目标编译。硬件测试是另一层证据，本篇不增加烧录步骤。

## 3. 准入与责任边界

| 文件 / 对象 | 职责 |
|---|---|
| `defconfig`、`src/cpu/Kconfig`、`src/tasks/Kconfig`、`src/Kconfig.build` | 固定当前平台与默认产品，三种 task 可选，保留实际需要的配置开关 |
| `scripts/platform_config.py` | 纯文件校验：目标配置、生成 C 头、Keil Target；不写文件 |
| `scripts/prj.py` | 预置选择、校验产品依赖、受控写回、工程操作 |
| `Makefile` | 检查实际输入路径、有效配置来源和入口；递归收集源码并生成工程 |
| `scripts/tkconfig/tkgen.c`、`header.tk`、`tail.tk` | 主机配置工具的界面、配置读写与本次保存标记 |
| `templates/Makefile` | 选择唯一目标模板 |
| 产品 `refresh_keil.py` | 检查生成输入，改写为产品相对路径，更新产品工程与生成配置头 |

### 3.1 单一配置来源

- 必须启用 CM4、CVM0146、UV5，以及恰好一个当前产品 task。配置开关值严格 `y` / `n`，不支持数字代替开关。
- 禁用的历史 CPU/core/task 和 IAR/GCC 目标开关可缺省或保留严格的 `n`；其他启用选择、未知启用平台、多选、重复平台键均拒绝。`CONFIG_CORE_MHZ` 是数值，不是 core 选择项。
- `CONFIG_IAR_REDIRECT` 是当前 ARMClang 的标准输出重定向历史命名，不是 IAR 目标选择，A2 冷启动探针继续使用它。
- `.config` 是空行、注释或普通 `CONFIG_NAME=字面值` 的单行数据。动态 Make 赋值、include、override、变量展开、续行均不允许，包括注释物理行尾的续行。`make.env` 可缺省；存在时只保存一条 `AUTOCONFIG_FILE = configs/…` 路径赋值，可有普通空行和注释。
- `cfg` 检查预置平台及任务成功后才改变活动文件；完整产品依赖及 Make/C 一致性由 `check` 验证。独立 `cfgc.py` 只转换格式，可用于构造测试输入，不执行平台准入或产品验证。
- `autoconfig.h` 必须是由 cfgc 或 Tk 生成的简单头文件，允许单一 `#pragma once` 或 Tk 的 `#define AUTOCONF_INCLUDED`、普通注释、`#define CONFIG_*` 及 Tk 的单次 `#undef CONFIG_*`。开启平台/任务必须正好定义一次且为 `1`；关闭的历史平台可缺省或有单个 `#undef`。不接受动态条件、重复平台声明或先定义再撤销。现有队列正十进制值及 A2 4000 ms 看门狗数值允许 C 头中的裸值或 Tk 生成的一层括号；这不放宽实际值。

### 3.2 Make 顶层与递归

```text
顶层 Make（MAKELEVEL=0）
    all / prj / export
          │  M=src/，TARGET=PRJ
          ▼
    detect_config
          │  .config / autoconfig.h / make.env 来自本根目录
          │  校验平台、产品和模板
          ▼
    prj_copy / prj_clr / prj_cfg / prj_inc / prj_add / cfg_stack
          │
          ├─ 内部递归 M=project/<产品>/
          ├─ 内部递归 M=src/.../
          └─ export 内部递归 TARGET=SRC
```

顶层不得直接调用上图内部生成目标或指定内部 M/TARGET。实际 Make 选择的路径需等价于当前根目录下的配置、头和环境文件；目标目录为 `build/`，模板根为 `templates/`。受管入口拒绝命令行或有效环境覆盖 `CONFIG_*` 构建选择；保留非选择器 `CONFIG_FILE`、正常 `PYTHON`、`SHELL` 及等价 `TOP_DIR`。此检查针对配置一致性，不是把可执行 Make 工程当成安全沙箱。

在正常顶层 `make export` 中，原有内部子流程写出 `export-src/`。它会替换该导出目录，应只在可重建的隔离副本运行。导出后仍需在脱离原源码树的环境中验证真实构建。直接操作底层 XML 脚本、手工编辑工程或启动其他 Make 文件不属于受管工程入口。

### 3.3 xconfig 写回

| 操作 | 活动文件 | 预置 |
|---|---|---|
| Save and Exit / Alt-s | 写入 .config 与 autoconfig.h，并留下本次保存标记 | 通过 check、cfg_stack、save-config 后才写回 |
| Quit Without Saving | 不产生新的保存标记 | 不写回 |
| Load Configuration from File | 读入当前界面 | 不写回 |
| Store Configuration to File | 此任意路径另存入口已关闭 | 不写回 |

每次 xconfig 开始、每次实际 writeconfig 开始均删除旧 `.config.saved`。同一 GUI 会话再次保存时，失败的第二次保存不会继承第一次成功标记。正常保存路径只在生成文件成功后创建标记。GUI 返回后以本次标记区分保存和取消，即使工作区已有旧头文件也不把其存在当成保存。脚本清除标记，依次执行 `check`、`cfg_stack`、`save-config`，任一步失败停止后续动作。

**主机工具与编码。** Windows Tcl 的系统默认编码可能是 CP936，而生成的 Tcl 脚本为 UTF-8。Make 写入仅含 ASCII 的临时 `.lconfig-launch.tk`，由其执行 `source -encoding utf-8 lconfig.tk`，并在正常返回、非零返回以及 xconfig_clean 中删除该临时脚本。Tk 读 .config 与写 .config/autoconfig.h 的文件通道均显式指定 UTF-8；嵌套 Make 使用 `$(MAKE)`，继承当前实际工具。这里仅修正主机工具，目标 C、SDK 和产品不变。

同一 UART 配置可能同时由 Console 依赖和驱动菜单写出。对每次实际保存，Tk 在完成依赖同步后的 tristate 值上去重：非平台同名同值只记录一次；出现相互冲突的值或重复平台声明时关闭写入通道、报错且不生成保存标记。这不是放宽 Python 对手工配置和平台头的检查。

没有选择预置时只保留合法活动配置。选择写回时，源必须为 `configs/` 下已存在、并且本身符合 CVM 平台任务合同的文件；路径不存在或指向历史配置时拒绝，不覆盖该文件。GUI 显式保存可能已改变活动 .config/header；校验失败不会承诺自动回滚这两份活动文件。不要在日常工作树以批量脚本自动试验选择与写回。

### 3.4 产品刷新与目标文件校验

两个产品刷新脚本读取原有 build/ulp/config.h，并要求唯一相应 task 和唯一开启平台。输入 XML 需只有一个 Target，Device=CVM0146，Cpu 包含 Cortex-M4，uAC6=1，pCCUsed 为 ARMCLANG 6.x。检查及路径处理成功后才改写产品工程、复制配置头；不将旧平台或 AC5 工程冒充现版本。

模板的编译器版本字段不是实际工具执行记录。正式目标验收还须记录 Keil/armclang 实际版本、构建状态及输入和镜像指纹。

## 4. 失败语义与验证要求

| 输入 / 异常 | 约定行为 |
|---|---|
| 旧平台或旧 task 预置、重名/不存在预置 | cfg 返回非零；原活动配置、头和 make.env 不因非法选择被覆盖 |
| 配置续行、动态赋值、多选、非法/不一致头文件 | 生成前返回非零 |
| CLI/env 注入构建选择，替换输入/模板/输出路径，顶层内部目标 | Make 拒绝生成 |
| 旧 XML、错误 Device/内核、AC5、多个 Target | 模板或产品刷新拒绝 |
| xconfig 取消/Store 或写回路径无资格 | 不写入所选预置 |
| Tk 同个符号值冲突或重复平台声明 | 保存失败，无成功标记；不执行后续预置写回 |
| 合格 .config/header，但缺产品生成文件或必要模块 | check 不通过，补齐实际输入后再生成 |

本期冻结的五个活跃预置及已有应用功能不改。验证按以下三层记录，不互相替代：

| 层级 | 验收要求 | 当前本文状态 |
|---|---|---|
| Host 与工具流程 | 五预置、历史/非法输入、Make 来源与递归、刷新、xconfig 保存/取消、Host 及 DBC 回归 | 专项结果另记 |
| 原生目标 | 五预置实际 AC6 构建、输入列表/哈希、HEX/MAP、资源对照；报告工具真实版本及差异 | 专项结果另记 |
| 硬件 | 与本次入口变更无关的实际产品功能，继续按独立台架验收合同 | 本期不增加实板通过声明 |

本次工具验证可使用原生解析器生成的 Tcl 与无图形 tclsh 执行实际 writer、保存标记及 UTF-8 读写流程。此方式即使通过，也只能记为无界面工具/流程证据；不能声称用户实际点击 GUI 操作已通过。交互点击、窗口行为仍需专门验证。目标构建也不能替代 A2 的真实正常 POR、旧责任隔离、实际停用和恢复证据。

## 5. CVM0146 单平台源码清理

2026-12-26，清理前基线为 `c12b93d10c2d955c136dd51211b5d97fa94e626c`。需要查找旧实现时可使用 `git worktree add --detach ../ufm-before-cleanup c12b93d`。该版本已限制构建入口，查阅旧源码不代表能构建旧产品。

- 移除 11 个旧 CPU 目录、对应系统初始化和外设后端、旧任务、旧工程模板及重复的 `templates/src`。移除旧 MAC 和 lwIP 平台适配，保留第三方协议栈源码。移除会误选 CH32 的静态配置头，目标配置由构建流程提供。
- 保持原厂 SDK/reg、四个 CAN 实例、CVM0146 时钟与 SysTick 算法、BASEPRI 阈值不变。仅保留 CM4 的中断嵌套测试。Linux Host 使用独立类型头隔离嵌入式 typedef 与系统 libc。
- `configs/` 只提供第 1 节所列五个预置。`scripts/tests/legacy_configs/` 中的 41 个旧预置仅在隔离测试目录内加载并验证拒绝。禁止通过旧驱动开关重新启用已删除的后端。
- 原工程固定加入的 `src/drivers/ucpd/ucpd.c` 只提供旧 USB PD 中断入口。五个预置均未启用相应通道。删除该项后重新生成 TurnLamp 和 Body Demo 工程，保留原有 XML 序列化格式。

### 软件复验

Linux 环境按文件运行 `scripts/tests/test_*.py`，21 个测试文件共 58 项通过。按第 2 节重建五份工程并与基线比较。基线在区分大小写的文件系统上用临时符号链接对齐 Project.uvprojx 与 project.uvprojx；本版由 Make 在复制时处理文件名。

| 预置 | 原工程 FilePath 数 | 当前 FilePath 数 |
|---|---:|---:|
| EVB | 118 | 117 |
| TurnLamp | 81 | 80 |
| Body Demo | 84 | 83 |
| A1 managed | 86 | 85 |
| A2 cold probe | 90 | 89 |

五份 autoconfig.h 逐字节一致。工程 XML 按统一换行比较，仅移除 UCPD 组，剩余源文件路径均存在。尚未在 Keil AC6 编译链接，未比较 MAP、镜像或执行实板测试。上板前需确认链接及向量表，并复测启动、CAN、UART2 与输出。

## 6. 源码与文档入口

- [根 Makefile](../../Makefile)、[项目配置和检查](../../scripts/prj.py)、[平台校验](../../scripts/platform_config.py)、[纯配置转换](../../scripts/tkconfig/cfgc.py)。
- [CPU 选择](../../src/cpu/Kconfig)、[产品选择](../../src/tasks/Kconfig)、[构建选项](../../src/Kconfig.build)、[模板选择](../../templates/Makefile)，以及 CVM0146 的 [SDK 源清单](../../src/cpu/cvm0146/Makefile)。
- [Tk 生成器](../../scripts/tkconfig/tkgen.c)、[Tk 配置读写](../../scripts/tkconfig/header.tk)、[Tk 按钮入口](../../scripts/tkconfig/tail.tk)。
- [TurnLamp 刷新](../../project/turn_lamp/refresh_keil.py)、[Body Demo 刷新](../../project/evb_body_demo/refresh_keil.py)。
- [编码规范](../04-工程规范/coding.md)、[文档规范](../04-工程规范/docs.md)；现有 [构建历史与交付说明](build.md) 中旧平台/IAR 与旧配置规则以本期当前支持范围为准。
- [A2 CAN 通道启动与恢复验收](../07-评审与验证/通信验收/A2-CAN通道启动与恢复验收.md)：保持既有软件、目标及实际板级证据的边界，与本次构建入口专项分别记录。

