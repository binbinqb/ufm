# PRJ 配套 APP 与 Bootloader：U2 离线验收

**2026-12-30 · binbina · 隔离候选，未迁入正式工程**

## 范围与决策

PRJ 继续保留独立、APP、Bootloader 三种角色。新建配套工程采用 v2，各有一个 Keil Target，工程名称不绑定角色。已有 v1 仍按原模板刷新。U2 只整理工程、保留协议和事务，不迁移 UDS 写服务，不生成或下载独立 RAM Flash Driver。原厂 SDK/reg 不写，正式 APP/Bootloader 未改。

    PRJ 角色、Kconfig、选源清单
      ├─ APP v2：src/main.c + src/diag/ + board/；原共享只读 UDS
      └─ Boot v2：src/main.c + src/upgrade/ + board/；原 Boot 升级事务
          ↓ 共享板级 CAN0、ISO-TP、Boot 布局与交接定义
      BeforeMake → AC6 → AfterMake → 各自 obj/<角色>/artifact/
                                               ↓ 只读 compare
                                         双镜像配对检查

厂商驱动选源沿用已验证基线，不表示启用所有外设。V2 定位独立 EVB，GPIO、时基、CAN0 固定，软件 CRC 可选，不开放额外 CAN 端口、CanIf/DBC 或另一个产品板。Keil 的 Boot 配置保留原 UFM_EVB_FLASH_BENCH=1，使 CAN_SEND_BUSY 按旧写入角色失败而不是沿只读回复路径重试。两套 scatter 分别表达原角色条件，保留分区、固定版本记录、8 B 交接区及 RAM Flash 执行范围。

## 代码、模板与选源

| 归属 | 内容 |
|---|---|
| tools/prj/ | 配套选源、Keil 角色配置、界面限定、刷新和离线校验 |
| templates/cvm0146_{app,bootloader}/v2/ | 单目标种子、固定布局与角色入口。刷新不覆盖手写内容 |
| src/boards/cvm0146_evb/diag/ | 两个角色共用 EVB CAN0/诊断端点 |
| src/mid/boot/ | 布局、交接、构建版本记录及读接口 |

文件只以相对项目路径生成。两个产品都不引用兄弟项目目录。工具初期仍与旧正式工程脚本并存，待 U3 迁入正式工程后只保留一个脚本来源。逐文件前像、候选摘要见同目录 u2-file-manifest.json，共 43 个路径，均不包含个人产物、正式工程、SDK/reg。

## 验收证据

| 项目 | 已验证结果 |
|---|---|
| PRJ Host | 25/25。新建/刷新、过期预览、保留手写、v2 两角色的单目标和角色宏、分组、软件 CRC 开关、禁用固定 CAN0 反例，以及更换工作区名称后刷新不变 |
| PilotBoot 真实 AC6 6.24 Rebuild | 0 错误、0 警告；镜像 42672 B，短构建标识 3BAC1C98；Code 40312、RO 2344、RW 0、ZI 4728 B |
| PilotApp 真实 AC6 6.24 Rebuild | 0 错误、0 警告；镜像 39544 B，短构建标识 DA2923B0；Code 37120、RO 2320、RW 84、ZI 4848 B |
| 链接与产物 | 实际 MAP/HEX/AXF、符号、选中工具链、翻译单元 .d 输入、BIN/SREC、镜像版本和摘要贯通；Boot SRAM 指令闭包 1608 B、76 条受约束分支 |
| 配对 | 原路径和改变目录名的产物副本均通过：CAN0 500000 bit/s，请求 0x7E0、响应 0x7E8，共用交接与固定版本格式 |
| 负例 | 不相同的波特率合同、改变的 SREC、缺失成功报告均拒绝；BeforeMake 缺编译器信息时撤销成功报告、清单和旧尝试标记 |

证据：u2-final-PilotBoot.log、u2-final-PilotApp.log、u2-final-gates.log；两套真实 verification.json 位于 PilotBoot 与 PilotApp 的各自角色 obj 目录。

## 放行边界

只确认隔离工程可生成、独立链接、按原结构刷新、完成离线构建与配对。依赖检查覆盖 AC6 .d 所列的项目编译输入，不声称盘点编译器自带全部系统头；配对是兼容性证据，不是签名或发布授权。本轮未运行台架，不声称 CAN 帧实际发出、免按键交接和擦写时序已经回归通过。此前验证结果仅作为迁移前对照。正式工程迁移和实板免按键升级仍是后续验收门槛。

## 独立复审与合入结论

- GPT-6.2 Astra High：功能、链接布局、复位交接、实际构建和配对门禁独立复审通过。
- GPT-6.2 Sol High：目录结构、Doxygen、Keil 分组、生成文件所有权独立复审通过；历史 README 中 v1 约束应后续明确标注适用范围。
- 43 个冻结路径已逐项核对正式仓库前像与候选 SHA256，合入后逐文件核对一致；合入后正式仓库 PRJ Host 回归 25/25。
- 仅合入 PRJ、v2 工程模板、公共板级诊断及 Boot 契约；原正式 product APP/Bootloader 文件和 SDK/reg 未修改。未执行台架烧录，旧 91 轮实板证据不可直接作为新产物证据。
- Git 按独立变更单元整理，尚未提交或推送（需先区分当前用户已有未提交基线）。U3 正式工程迁移前需要新版本独立 EVB 验证，并确认 Keil 不再占用正式工程。

### 后续实板验收（2026-12-30）

已完成新生成 Boot/APP 镜像一次有效区域读回与免按键 CAN 升级，1/1 成功；本次从旧 APP 发起，新 APP 启动及身份验证通过，新 APP 主动发起仍待 U3 验证。详情见 [U2-PRJ配套工程实板验收](./U2-PRJ配套工程实板验收.md)。首次整片只读预检出现 AHB ECC 标志，正常复位后按照既有有效区间读法逐阶段验证，无新增 ECC；不是整片逐字节证明。
