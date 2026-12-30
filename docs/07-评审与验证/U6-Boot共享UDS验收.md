# U6 · Bootloader 接入共享 UDS 验收

状态：隔离冻结候选，Host、目标构建及离线配对证明软件路径；最终双审和独立 EVB 实板由主任务验收。  
作者：binbina　日期：2026-12-30

## 1. 设计目标与不变项

保留已验证的单槽 CAN 升级时序。APP 10 02 → 7F 10 78（实际 TX 完成）→ 软件复位 → Boot 50 02 → 34/36/37 → 11 01/51 01 → 新 APP。S2 仍只用于救援。原 Boot 准入、Flash 协议、固定 APP 地址、8 B 镜像对齐、256 B Section 编程、CRC/metadata 提交顺序、Cache/PFlash 预取、严格 ECC、异步日志不改。没有启用 27/3E/31、量产鉴权、双分区、外部 Flash Driver 或通用设备抽象。

~~~mermaid
flowchart TD
  A[CAN0 物理地址过滤] --> B[ISO-TP 单请求]
  B --> C[公共 Uds_Run 静态 SID 表]
  C --> D[Boot 产品角色 boot_diag]
  D --> E[6 个共享 UDS typed 编解码]
  D --> F[boot_protocol 单事务 owner]
  F --> G[boot_image / boot_target]
  G --> H[原 PFlash / ECC / 256B]
  D --> I[U4 单作业: 首78]
  I --> J{对应 TX0 实际完成?}
  J -->|是| F
  J -->|否| K[撤销 gate / 清旧 RX / 不重做]
  F --> L[终态 74/76/77 或 NRC]
  D --> M[11 01 / 51 01]
  M --> N[确认 TX 后复位]
~~~

共享栈负责 SID 分发、保留原请求、P2/P2*、互斥作业和发送生命周期。产品静态六个 wrapper 只做准入、调用公共 typed codec、调用同一个 owner、安排作业；原 raw SID switch 不进入目标。旧 U5 完整参考实现保存为 tests/legacy_protocol/，增加 Host 专用编译门禁。实际编译符号及 AXF/HEX 独立重导门禁要求新共享路径并禁止旧 dispatcher 和未实现的通用下载占位函数。

## 2. SID 与职责

| SID | 共享 service 输入输出 | 产品与介质 owner |
|---|---|---|
| 10 | 精确 raw 02、50 02/P2/P2* 参数编码 | 通过维护准入进入 READY；APP 启动交接直接提交 50 02，不伪造 RX |
| 11 | 精确 raw 01、51 01 | 仅 DONE + image_valid；单作业终态同步确认对应 TX0，再原系统复位 |
| 22 | 精确单 DID、已有搜索及响应编码 | 提供 F189/F1A0 的动态值；原工程 Boot 未注册版本扩展 DID，APP 已有版本 DID 不改 |
| 34 | 精确 11 byte、DFI00、ALFID44、BE addr/len、74 20 01 02 | READY/固定 APP 地址/对齐及有效范围，首 78 确认才擦除 |
| 36 | sequence + 原始数据 view 不复制、76 + seq | DOWNLOAD 里的所有 36 首先 78，包括非法请求；实际确认后校验/程序一次，错误保留原 NRC13/31/73/72 |
| 37 | 精确 5 byte，四字节 BE CRC，77 | DOWNLOAD/已传总长；错长使事务 FAILED；实际验证/提交后才 77 |

物理过滤不变。已注册 SID 的 minLen=1 使角色 gate/state 早于具体长度，22 仍先于维护门，错误顺序保持原规则；未知 SID 在维护 gate 关闭时返回22，开启时11。活动期间新的原始帧由独占 RX 丢弃，不向 ISO-TP 投递 FF；不存在等待中的第二 raw dispatcher。旧协议参考 fixture 中忙状态逻辑 NRC21 仍保留，真实活动作业不执行其他请求。

## 3. 单作业和时间边界

~~~text
34/37:
  typed receive -> owner prepare (无介质 I/O)
  -> 78 accepted -> 同步确认 TX0 -> 一步擦除/CRC/commit
  -> 每轮复核 link -> pending / terminal

36:
  DOWNLOAD -> 78 accepted + 同步 TX0 确认
  -> retained request view -> 原长度和序号校验 -> 单次 section
  -> 原 readback -> 76 / NRC（未知结果不再写）

11:
  exact 11 01 / DONE+valid -> 51 01 -> 对应TX确认 -> NVIC_SystemReset
~~~

采用原 50 ms / 5000 ms P2/P2* 及原 1 s 或 4 erase / 32 CRC steps fallback；新单作业可见时间总上限 120 s。时钟可能在掩 IRQ 的 Flash 操作期间停滞，因此这些是可见时基与工作步边界，不构成绝对物理命令截止保证。Boot 原协议没有 S3 会话退出，U4 server 始终保持 DEFAULT，将实际编程状态保留在唯一 owner。APP 原行为不变。

U4 在每一步和每次发送后复核 gate 与现有 link continuity，停止时先闭维护许可再 Abort；取消不回滚已提交介质，也不重复命令。忙期 RX 丢弃，终态发送前最后丢弃一次旧硬件 RX，避免终态发出后误清 Tester 下一请求。Startup 50 仍仅检查软件接收，真实 78/51 必须物理已确认。

## 4. 路径组织和版本证据

| 类别 | 文件 |
|---|---|
| 共享协议 | src/mid/uds/user/uds_service{10,11,22,34,36,37}.c/.h（12 修改；旧同步入口保留，37 旧占位只标记未用参数） |
| Boot 产品 | project/bootloader/src/main.c、src/upgrade/boot_protocol.c/.h、src/diag/boot_diag.c/.h（新 diag 两文件） |
| 真实工程 | project/bootloader/project.json、bootloader.uvprojx、generated/prj/manifest.json，由 PRJ 正规 refresh |
| 模板 | templates/cvm0146_bootloader/v2/template.json、src/main.c、src/upgrade/boot_protocol.c/.h、src/diag/boot_diag.c/.h、README.md |
| PRJ 与放行 | tools/prj/paired.py、catalog/cvm0146/paired.json、build/check_targets.py、build/artifact_package.py |
| Host | project/bootloader/tests/legacy_protocol/ 原 U5 C/H（新增防护）、test_boot_core.py、test_shared_boot_owner.py、test_artifact_package.py、test_production_boot.c/.py（新生产差分） |
| 设计 | project/bootloader/README.md、BOOT-V1.md |

40 路径，32 替换、8 新增、无删除；完整前像与候选 SHA256 见 u6-file-manifest.json。142 个 SDK/reg 文件逐字节未动；boot_image、boot_target、linker、boot_timing 原实现未修改。APP PRJ refresh 无生成差异；共享 10 parser 重用后 APP 行为及实际链接体积保持。

## 5. 验证

- Host 32/32，日志 final-host.log。原 31 项仍通过，其中 NOR/旧 Host prototype 显式使用 U5 参考 dispatcher（不能误称现生产）。新增生产角色实际编译公共 UDS/ISO-TP 六 service + Boot typed owner，与独立编译改名的 U5 原协议参考逐响应比较、APP 及 metadata 的内容和擦写次数完全一致。覆盖准入/NRC、仅六 SID、首 78 未确认不擦写、错误/断链、发送内撤销、非法 36 先 78、非法 37、4 erase 步续 78、51 确认失败不复位，未模拟真实 ECC 或 CAN 硬件。
- Boot Keil AC6 0E/0W，46400 B，相对 U5 42672 B 增 3728 B；Code43920、RO2428、RW36、ZI4888，相对 U5 RW0+ZI4728 增 196 B RAM。原 SRAM 执行闭包 1608 B / 76 条有界分支保留，基址因 RW +36B 位移至 0x1fff0824。实际 MAP/AXF 已通过角色符号查证，旧 dispatcher/编程占位不进入真实目标。
- 最终 APP 与 Boot 产物、配对及哈希见本目录真实构建报告（补充最终记录）。

## 6. 实板边界

独立 EVB 完整升级一次即可验证本阶段实际新 Boot 路径：安装已审查配套 Boot/APP，正常 APP 自动进 Boot，记录 78/50/34/36/37/51 和新 APP 版本及最大响应延迟；S2 不需要。实板成功不等于全场景掉电、实际攻击授权或量产验收。候选执行期间没有操作实板、正式源码或 Git。

### 最终冻结产物

| 角色 | Build ID | BIN bytes | CRC32 | SHA256 |
|---|---|---:|---|---|
| Boot | AC0859F5 | 46400 | 1d2d1438 | 1eef6b102924c7a0c8359c2c4c26edaf465254337ffbe150eb8d721317a33736 |
| APP | 1C743629 | 40952 | b1ebb86b | 9ad909feba1f548c91e8e1472cb895ddb80b89f8718464d70e59f72168b654a7 |

两目标真实 Rebuild 各 0 Error / 0 Warning；最终离线配对 CAN0 500000 bit/s、0x7E0/0x7E8 通过。APP 与已验 U5 等长、CRC 相同，逐字节仅固定版本记录 0x40C–0x42F 中 36 字节差异。两份完整实编 verification.json 已复制至本目录 final-bootloader-verification.json / final-app-verification.json；对应 final-*.log 为真实 Keil 构建日志。

## 7. 正式合入与独立 EVB 验收（最终结论）

状态：**U6 正式工程验收通过（Host、AC6、离线配对和一次定向实板闭环）**。前述第 1～6 节记录的是隔离设计与冻结候选；本节追加正式合入后的最终证据，以本节 Build ID 和产物摘要为准。

### 7.1 合入及审查

- 最终冻结清单为 40 路径（32 替换、8 新增、无删除），清单 SHA-256：`0f4b4fc59645edbcfe35642244963b2d30ac513ed81a33d6ad7e9e9a6a0f781d`。两个独立审查均放行，逐项核对候选和正式前像。原厂 SDK/reg 不变，原 Flash 执行、介质校验和链接分区保持。
- 正式工作区重新执行 Host 32/32，通过；日志 `live-host.log`。真实生产 Boot 角色与旧 U5 参考独立编译并作报文、状态、介质效果差分，原参考 dispatcher 仅存在于 Host fixture。
- 两个正式 Keil AC6 工程重新 Rebuild，各 0 Error / 0 Warning。日志 `live-app.log`、`live-bootloader.log`；真实报告 `live-app-verification.json`、`live-bootloader-verification.json`。离线配对验证一致：同一单槽布局、交接区 0x1FFF03F8/8 B、CAN0 500 kbit/s、物理请求 0x7E0/响应 0x7E8。
- 链接确认实际 Boot 使用公共 Uds_Run、Uds_Init、六个共享服务的 typed 编解码及唯一 boot_protocol owner；旧 boot_protocol_request、通用下载占位和 FlashDrv_ProgramPhrase 均未链接。SRAM 繁忙区 0x1FFF0824–0x1FFF0E6B（共 1,608 B，76 条有界分支），Flash 加载地址 0xAEF8。与 U5 的 SRAM 闭包相比仅 1 字节属于 cvm_mcu 地址链接重定位，剩余 1,607 B 一致。

### 7.2 正式实编、实际烧录与升级产物

| 角色 | Build ID | BIN bytes | CRC32 | BIN SHA-256 |
|---|---|---:|---|---|
| Boot | 88C97911 | 46400 | 1D2D1438 | ebed0aa59e374053fc20a2464cf01c2ed9ceb5f42a707bdc93d0b8c967711848 |
| APP | CF832B57 | 40952 | B1EBB86B | 96c060de994e70c32ddfb6433c708ad3caf3042105e37d7020ea1fcb41172b31 |

正式 Boot HEX SHA-256：`c9acf977f2a1a28fd489ebc54272213af84a2ddc790e9543db19771e75dfbae3`。正式 APP SREC SHA-256：`f2e32e995663305ca0f398c2e21302f15829fa3e550d324bc1d6323b3826dd8b`。实际读回的 Boot/APP BIN 与上表逐字节一致。

### 7.3 一次真实升级闭环

独立 CVM0146 EVB 保持原经验证的 12 月 30 日升级入口及工具：起始 Boot BA9BC50D / APP FB246229（U5）；首先只在 Bank0 安装 U6 Boot 88C97911，烧录器报告受影响范围为 47,104 B；实际仅对 46,400 B 有效 Boot 镜像、旧 APP 和原 16 B 提交记录进行读回核对。随后**只进行一次目标 CAN 升级**，由已运行的 U5 公共 UDS APP 主动发起，使用未修改的上位机协议，由 U6 共享 UDS Boot 完成擦除、传输、CRC 验证、提交和复位，最终进入正式 APP CF832B57。未按 S2，未重试。

~~~text
U5 APP (FB246229)
   | 10 02 → 7F 10 78（对应发送确认，自动复位）
   v
U6 Boot (88C97911) / 50 02 / B0/READY
   | 34 → 78 / 74 → 36 × 160 → 78 / 76
   | 37 → 78 / 77 → 11 01 / 51 01（对应发送确认）
   v
U6 APP (CF832B57) / A0 / 实际版本与状态读回
~~~

| 观测项 | 实际结果 |
|---|---:|
| 完整 CAN 升级 | 1/1 PASS |
| 10 02 到 51 01 | 18.4877 s |
| 首 78 到 50 02 | 44.365 ms |
| CAN trace 总帧数 | 12027 |
| 0x36 数据块 | 160 |
| FC/CF 对数 | 5760 |
| 最小 / 最大 FC→CF 主机观测时延 | 1.6642 / 3.9118 ms |
| 提交记录（16 B） | f89f00006bb8ebb155464d31aab9b2ce |
| APP Cache / SIM_FLASH | 0x000001C5 / 0x00000201 |
| 有效区域读前/读后 FSTAT | 0x00101280，无新增 ECC 标志 |

原始证据保存在独立台架记录 `U6-board-20261230/`：`result.json`（SHA-256 `6d77b98cd563bea75ce4a078391c44ac9ec850666cf36e627d9bc5f53e81ea4e`）、`can-trace.txt`、三阶段身份记录及有效范围 Boot/APP/meta 读回、J-Link 记录。成功后板上保留 U6 双镜像正常运行。

### 7.4 结论及保留事项

本次验收证明原单槽升级正常链路在共享 UDS Boot 下保持兼容，真实介质写入、CRC 提交以及正常启动通过。Bank0 受影响范围由烧录器日志报告；J-Link 只对已提交镜像的有效长度和 16 B metadata 进行读回，不扫描未编程 / 未知 PFlash。不得将本次证据表述为全 PFlash 逐字节一致；未触及 DFlash，未做整片擦除。主机 FC→CF 观测时延不是全物理总线或 Flash 硬件最坏时限。一轮成功不是长期、批量成功率，也没有完成掉电、异常负载、实车、量产鉴权或安全完整性验收。

保留原有内部 SRAM Flash 命令执行方案；独立可下载 Flash Driver、额外 SID（包括 27/31/3E）、量产鉴权、双分区及完整掉电故障注入/恢复验证继续延期，未新增任何正式许可。后续仅按真实产品需求分项重新开启，不在 U6 扩展协议或重新进入原厂 SDK/reg 修改。
