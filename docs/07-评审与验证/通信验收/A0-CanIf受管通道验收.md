# A0：CanIf 受管通道验收

> **公开候选边界：** 下文为已记录的对应冻结候选历史证据；公开分单元候选不包含用户私有 GPIO 声明和独立共享通信矩阵变更。A0 洁净分单元链实际 Host 5/5 方法通过；后续最终 S2 的五目标构建见[S0–S2 洁净公开候选复验](../平台收缩验收/S0-S2-CVM0146单平台验收.md#7-洁净公开候选复验)；历史实板结果仅用于对应实测镜像，不自动成为新候选或全部产品的板测结论。原始设备日志、抓包和私有证据不随仓库发布。

**2026-12-25 · 软件专项验收**。本阶段按照 [CanIf 受管通道设计](../../03-框架设计/通信层/CanIf受管通道设计.md) 完成 opt-in 中间件控制基础。通过范围仅是 C 实现、Host 及目标构建；没有实板受管运行、物理停止、唤醒、旧邮箱隔离或 CanSM/ComM 集成验收。下阶段必须独立核对这些事实。

## 1. 验收对象、缺陷与修正

原通道依赖初始化后一律在线/注册，不能准确表达受管生命周期；普通 RX fence 未覆盖无协议 fence 的 route；链路状态的短断档需要保留，不能只看恢复后 ACTIVE。A0 引入显式身份、CLOSED/RX_ONLY/FULL、attach 状态、上层 token 镜像及 sticky 事实，复用原 CanBuf 与 TX 策略，默认产品不启用。所有初始化、控制、实际状态采样、旧 SW TX 的统计清除都在前台，ISR 仍沿用静态 SPSC。

依据经过独立功能/规范复审的 G2 V3（SHA-256 `3a2b3a50131ddd698a917ba48b0664e2133b98cb096e4fa735a2836ba784015e`）。本次选定下列实际代码/测试指纹，未修改 SDK/reg 或 CAN 驱动组织：

| 文件 | SHA-256 |
|---|---|
| src/mid/canif/canif.c | `7ffb3938456d06464585cd6e83fa809aa4654ef3bdd411901e6c24faba0317e0` |
| src/mid/canif/canif.h | `b53b3d050f9f1f24c1f178c2d3e58b1fe939abfed1bbe006c0ecf3a9c4be7179` |
| src/include/ulp/canif_managed.h | `fc100f0382d725317d8ec3b0613cc5076a154927cba087d5d4b9d72582c45baf` |
| src/mid/canif/can_buf_rx.c | `62f1d33727fcf9942191ff327b346d6c2478c62be374e841b884e6faa14e526e` |
| src/mid/canif/can_buf_rx.h | `e0022785c0996dada359ed370b97ef97b870ff8bfb477bf69b865a89273cbf74` |
| src/mid/canif/Kconfig | `ddae08d83332bfe5280bd2b250f15ffe666459566b8461961e59e3ac9c16f085` |
| tools/can_dbc_tools/tests/canif_managed.c | `f56ea0a0c91e4ea83a783fa12750aab1c5ad4d32f7f0796e8dfb02e10365a84a` |
| tools/can_dbc_tools/tests/test_canif.py | `001a53a8e41bd20e39263107871b4bd1d10ae18c11a418bac3c8460ba43ab60a` |

功能与规范两次独立审查均通过上述同一候选：检查了静态身份/回调失败撤销、门与软件责任、开门资格与短代际变化、共享 RX 队列生命周期、命名、Doxygen 和受管配置裁剪。Host 使用 MinGW GCC 16.2.0、Python 3.12.10、cantools 45.3.1；全部临时构建，不污染仓库 build 目录。

## 2. Host 验证

| 工况/方法 | 实际结果 | 范围 |
|---|---|---|
| `tools/can_dbc_tools/tests/test_canif.py` | 5/5 方法通过；新增 managed 8 场景 × 3 种 RX 容量（1/2/8）× 2 ABI（native/short-enum）= 48 个独立执行，另 2 次 opt-in legacy 执行 | 原有四个测试方法亦通过；真实 CanIf/CanBuf C，替代实际硬件。 |
| `python -B -m unittest discover -s scripts/tests -v` | 43/43，通过，无跳过 | 脚本与基础运行回归。 |
| EVB Body Demo Host | 52/52（26 × 2 ABI） | 既有产品行为，未成为受管 A1。 |
| Demo wire | 9 帧、11 黄金向量、22 错误 DLC、8 错误 raw range 均通过 | native/short-enum trace SHA-256 `27941d95dce9ef407d3b7e307eab23c61a1044143847968e7088d09be4c07a5e`。 |
| 全量 DBC 收集 | 36/42 通过；2 failure + 4 error | 6 项与 **冻结的 A0 之前代码** 完全同样复现，不计作 A0 新回归，但全套不能宣称通过。 |

全量 DBC 的未通过项目如下。当前产品配置已去掉 CAN1，而旧 fixture 仍按两总线/11 项验证；本次没有修改生成工具，不为 A0 强行将这些旧测试调绿。

| 测试 | 两份实际树上共同结果 |
|---|---|
| test_distinct_dbc_and_node / test_index_tables_with_sparse_one_way_channels / test_invalid_project | 访问 buses[1] 出现 IndexError |
| test_runtime | 缺少 dbc_can1、can1_bench_request_valid_count |
| test_session_editing | dirty False |
| test_stability_and_guard | 7 != 11 |

直接判定：本轮增量 CanIf 用例通过，既有 DBC 六项缺口仍开放，后续配置工具/测试配置工作需核对并修复，不改变真实产品的单总线输入来迁就旧 fixture。此结论凭同一输入上的 pre-A0 复现，而不依赖历史 PASS 记录。

## 3. 目标构建与资源

A0 开关关闭的 3 个预处理输入输出逐字相同；启用的 3 个 strict C99 编译单元均通过。最终启用版采用 EVB Body Demo 的独立 compile-only 预设：84/84 编译通过，0 error/0 warning。与实际关闭版资源基线比较：

| 指标（字节） | 原基线 | 启用 A0（仍走 legacy 产品入口） | 增量 |
|---|---:|---:|---:|
| Code | 121856 | 123112 | +1256 |
| RO | 3508 | 3508 | 0 |
| RW | 1080 | 1168 | +88 |
| ZI | 10524 | 10524 | 0 |

启用版 MAP SHA-256 `85c91ac13e2a6dc1c8ba30d8cc524aca2d3a59fc5e540929a27c4e881157fdf0`；HEX SHA-256 `7df68b30f2eee628c4d22949a1f9338b3c552c15b301c831476163055e65ac67`。8 个受管 API 都实际编译进 canif.o，目标反汇编有 DMB，无 libatomic 辅助符号；由于该 Demo 仍使用旧入口，未调用的 managed API 被链接裁剪。RW +88 是两通道 × 44 B 的 A0 受管配置字段代价；不能把这组数字宣称为 A1 完整受管运行的 RAM/ROM/时间开销。

默认关闭预设均实际重新构建，对照本轮开始时同预设的真实基线，0 error/0 warning、HEX 逐字节相同，MAP 总量相同：

| 预设 | 构建 | Code/RO/RW/ZI（字节） | 产物 HEX SHA-256 |
|---|---|---|---|
| CVM0146 EVB | 118/118 | 225668 / 13552 / 2624 / 23116 | `6840604a06ea4196e12432f1e6b5dd3e01b17c0986d71f08960acc112002f7a9` |
| TurnLamp | 81/81 | 89472 / 2552 / 480 / 9548 | `edc64977f942e48567cb188658b441711acd7c42e473b63c60091baf8e8c4ee5` |
| EVB Body Demo | 84/84 | 121856 / 3508 / 1080 / 10524 | `bae932c19d401644b249cf5a0c4dc0d5e73d89a4495722466083b0bad82ad678` |

同一已编译的受管对象额外做强制保留 8 个 API 的 ARM 链接故障检查（不改源代码、不生成/烧录正式固件），全部符号可解析，无原子辅助符号；诊断 MAP 124716 / 3508 / 1168 / 10524 B，SHA-256 `6c5dffdef462e2adac2b824e671f1c76eaa654b4d048b3cb018c93750f3793aa`。该 MAP 是链接完整性证据，不代表实际 A1 入口或者运行态资源。

SDK/reg 的 142 个文件在冻结基线、最终构建及当前目录上逐文件一致。原始对照及构建报告在本地输出目录 本地隔离验收证据（未公开）（`final-default-image-comparison.json`、`candidate-final-reports/`，强制链接证据为 `candidate-final-reports/a0_on/managed-link-proof.map`），仅保留结论摘要于正式文档。

## 4. 结论与未验证项

A0 代码双独立审查、增量 Host、strict C99、真实目标的默认预设回归与受管对象链接均完成；全量 DBC 仍有 6 个已复现的既有失败。对本阶段不追加底层抽象，不以测试成功代替物理停止证据。下一阶段按 G2 续接 A1 的产品门控、CanSM/ComM 和独立 Host fake，不能以 canif_managed_detach、清软件队列、gate CLOSED、原厂 init(NULL)、HW 无 ACK 或一次健康状态伪造首次启动/旧邮箱隔离/实际休眠。A2 及之后的真实实板激励另按验证计划，当前没有做烧录或上板。
