# DBC-08 三产品回归与生成物放行

从仓库根目录运行。先准备本仓库要求的 Python 依赖和 PATH 中的 GCC；无需特定虚拟环境。将日志写入一个尚不存在的目录，不会重写三个产品的生成目录或启动台架。

~~~powershell
python -B tools/harness/dbc_release.py --output outputs/dbc08-host
~~~

| 阶段 | 实际检查 | 不代表什么 |
| --- | --- | --- |
| 生成物 | 三产品分别执行真实只读 DBC check；将同一配置生成到独立证据目录，逐字节比对正式 codec、CanCfg、CanIfCfg、绑定、RTE 和生成的 Makefile。记录参与的 DBC/项目/映射/模型输入及输出 SHA-256。 | 不把手写邻居或 Keil 配置头算作 DBC 生成物。 |
| EVB | 公共工具 Host 全套含 EVB 前台/错误路径、两套矩阵的独立黄金载荷和兼容性用例。无跳过，未运行用例视为失败。 | 不是实车或 CAN 硬件测试。 |
| TurnLamp | 原有按钮及真实上层通信代码 Host 测试。 | 本产品脚本只承诺 GCC 默认 ABI。 |
| Body Demo | 正常、受管、冷启探针、NM 生命周期；原生与短枚举两种 ABI。独立 wire oracle 用手工位走查、cantools 与编译后的实际 codec 检查黄金载荷。 | 不重复超出这些场景的底层故障注入或实板测试。 |
| AC6（可选） | 核验五套隔离全量重建证据。实际目标、配置头、源/头依赖、链接脚本、使用的生成物以及 HEX/AXF/MAP 逐项核查。 | 本命令不会运行 Keil；不提供证据就是 TARGET NOT_RUN。 |

工具必须实际执行 DBC-08 的信号组编辑和生成校验用例；Body Demo 必须在两种 ABI 下都通过 `tx_schedule` 和 `tx_schedule_mode`。缺任何一项都不放行。

证据目录可在仓库外，也可放在仓库的 outputs/ 中。正常无目标证据时退出 0 只表示 Host 通过，release.json 明确标记 HOST_ONLY；需要放行目标产物时，必须提供本次对应隔离构建的完整证据，取得 release=PASS：

~~~powershell
python -B tools/harness/dbc_release.py --output outputs/dbc08-release --target-evidence T:\work\dbc08-ac6
~~~

目标证据采用以下现有隔离构建布局：

- 证据根 summary.json 的 results 按 evb、turn_lamp、body、body_managed、body_cold_probe 分类，依次对应 configs/cvm0146.config、turn_lamp.config、evb_body_demo.config、evb_body_demo_managed.config、evb_body_demo_cold_probe.config。
- 每项提供 preset（不带 .config）、config（实际 config.h 的 SHA-256）、units、compiled、errors、warnings、artifacts。artifacts 三个必填键为 .hex、.axf、.map，值包含 obj/ 下文件名 file 和文件摘要 sha256。
- 每套目录保留实际 build.log、compiler-inputs.json（编入工程的工作树相对路径到 SHA-256）、work/ 完整隔离工程，包含实际 Keil 工程、.config、已编译配置头及 obj/ 下 .d 依赖、HEX、AXF、MAP。EVB 使用 work/build/project.uvprojx，另两产品使用独立产品工程路径。工程由原有 cfg/cfgc、make prj、两外置产品 refresh_keil.py 准备，AC6 全量 Rebuild。
- 保留实际构建工作树，包括 Make/Kconfig、工程生成脚本与模板，不是只保留构建目录。放行工具对比这些文件的字节与当前源码，再检查实际 Keil 目标选项是否与当前产品工程或 EVB 模板一致（EVB 由 make 写入的字段另对照构建留下的 make-prj.log）。优化、调试选项或构建定义变更后，旧目标证据不能用于放行。不支持通过局部脚本或目标组、文件覆盖编译选项。
- 工具对照当前候选和实际构建工作树，而非仅信任 0E/0W 文字；实际生成的 version.h 只记录身份，不与未构建源树比较。此流程是对受信任本地构建结果的一致性复核，不是签名或防篡改证明。

任何未完成生成事务、生成物过时、文件字节不匹配、Host 失败、提供的目标证据不完整或不符，都不能放行。不要同时生成、修改配置、编译和放行；直接点击旧 Keil 工程 Build 不自动执行本检查。出现残留事务时按 DBC-07 的恢复说明处理，不手动去掉标志后直接烧录。

汇总 release.json 与步骤日志、单测结果、Body Demo 场景与 wire 记录一同留证；面向台架的指标与结论应另行记录，命令始终标记 BOARD NOT_RUN。

## 本期联合执行结果

最终 C3 + 放行工具 19/19 步完成，Host PASS / Target PASS / BOARD NOT_RUN。DBC 99/99、证据校验 6/6、五套真实 AC6 0 错误 0 警告。本工具不自动上板；独立实板记录见 [状态报文调度验证](DBC-08-状态报文调度验证.md)，不可将其未验证场景算入统一放行。两名独立审查均 PASS；编译优化项、源文件更新、逐组参数和缺失专项结果反例均被拒绝。
