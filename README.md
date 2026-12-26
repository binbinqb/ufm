# UFM 嵌入式软件框架

快速定位：[平台建设目标](docs/01-总体设计/UFM平台总体建设目标与设计原则.md)说明要交付什么；[当前框架差距审查](docs/07-评审与验证/UFM当前框架差距与整改审查.md)区分现有证据和交付缺口；[完整框架建设与整改路线](docs/06-开发与交付/UFM完整框架建设与整改路线.md)给出依赖及验收门槛。后两份为审议稿。

UFM 用 Kconfig 选择产品和功能，用各级 Makefile 收集源文件，再由脚本生成 Keil UV5（ARM Compiler 6）目标工程。当前受支持目标仅为 CVM0146/Cortex-M4，保留 CVM0146 EVB、TurnLamp 和 EVB Body Demo 三个产品入口；另外的 A1/A2 配置是专项试验，不代表量产功能。其他 MCU 的实现与工程模板从 Git 历史查阅，旧预置仅作拒绝测试样本，Host 测试仍独立使用主机工具链。见[单平台构建与历史平台归档](docs/06-开发与交付/UFM单平台构建与历史平台归档.md)和[S0—S2 软件/构建验收](docs/07-评审与验证/平台收缩验收/S0-S2-CVM0146单平台验收.md)。

## 第一次打开工程

1. 看 [EVB 构建配置](configs/cvm0146.config)，确认目标 MCU、板卡、工具链和调试开关。
2. 从 [主循环](src/tasks/cvm0146_evb/cvm0146_evb.c) 跟到 [控制请求](src/tasks/cvm0146_evb/evb_load_requests.c)、[S2 消抖](src/tasks/cvm0146_evb/bcm_lamp.c) 和 [GPIO 执行与回读](src/tasks/cvm0146_evb/evb_io.c)。
3. 看 [工程构建与产品迁移](docs/06-开发与交付/build.md) 区分当前路径和规划路径。先按 [验证手册](docs/06-开发与交付/testing.md) 检查现有生成结果，再做改动。
4. 评审和排期先读 [总体设计](docs/01-总体设计/EVB试点与阶段目标.md) 和 [首轮评审记录](docs/07-评审与验证/review.md)。设计目标不代表固件已经实现。

## 按问题查文档

2026-12-21 各批 EVB 的实测、仅构建和未测范围见 [CVM0146 EVB 联调记录](docs/07-评审与验证/验证记录/board-test-2026-12-21.md)。不同镜像的结论不能互用。

| 我要了解 | 阅读入口 |
|---|---|
| 先做什么、什么可以等 | [总体方案和交付范围](docs/01-总体设计/EVB试点与阶段目标.md) |
| 文件放哪里、新产品怎么建立 | [目录、构建、生成与交付](docs/06-开发与交付/build.md) |
| MCU、板级、基础服务、NVM 的边界 | [平台与系统模块](docs/03-框架设计/基础与运行/platform.md) |
| 报文从中断到应用再发回总线 | [CAN Driver 与 CanIf](docs/03-框架设计/通信层/canif.md)、[DbcComm 与诊断](docs/03-框架设计/通信层/communication.md) |
| 应用如何复用、哪些数据需要长期保存 | [应用数据与负载控制](docs/05-产品与示例/CVM0146-EVB/load-control.md) |
| 超时、首次发送、故障恢复 | [运行时序专项](docs/03-框架设计/基础与运行/runtime.md) |
| 如何编写和审查代码 | [编码规范](docs/04-工程规范/coding.md)、[测试及验收](docs/06-开发与交付/testing.md) |
| 设计还有什么风险、下一步改什么 | [评审记录](docs/07-评审与验证/review.md)、[分批实施清单](docs/06-开发与交付/阶段验证/refactor-stages-0-10.md) |

模块资料就近维护。已有 [DBC 模块说明](src/mid/dbc/README.md)、[早期 CAN/RTE 方案](src/mid/dbc/DESIGN.md)、[生成器说明](tools/can_dbc_tools/README.md) 和 [EVB 矩阵说明](src/tasks/cvm0146_evb/README.md) 继续保留。遇到新旧方案差异，先查评审记录。当前可调用接口以工作树头文件为准。
