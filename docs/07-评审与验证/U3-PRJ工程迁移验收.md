# U3：正式 APP / Bootloader PRJ 工程迁移验收

**2026-12-30 · binbina · 合入与离线验收完成；本轮实板待验**

## 范围

沿用 U2 已验证的单目标 v2 工程；不调整升级事务、写入准入、Flash 算法、ECC、256 B Section 粒度、Cache/PFlash 预取切换或 UDS 状态。S2 仅用于救援。未引入独立 Flash Driver、第二个 UDS dispatcher、SDK/reg 修改。

    APP:   10 02 -> 7F 10 78 -> 自动软件复位
    Boot:  50 02 -> 34 -> 36 -> 37 -> 11 01 / 51 01 -> 新 APP

## 迁移、文件组织和前像

正式 UFM 工作区已按冻结清单完成 74 路径的合入：26 新增、32 迁移/退役、16 替换。逐路径相对位置与 SHA256 为 u3-file-manifest.json；正式合入前像另存 integration-originals，不混入项目、不提交设备日志及构建产物。原始产品资料和用户设置保留。

| 原路径/内容 | 最终组织、职责 |
|---|---|
| project/app/app_entry.c、app_diag.*、boot_version_target.c | project/app/src/main.c、src/diag/、board/ |
| project/bootloader/boot_entry.c、boot_target.* | project/bootloader/src/main.c、board/ |
| boot_image.*、boot_protocol.*、boot_timing.h | project/bootloader/src/upgrade/，原实际升级事务 |
| evb_link.*、evb_diag.* | src/boards/cvm0146_evb/diag/，U2 已共享、删除原 Boot 冗余 |
| boot_layout、boot_handoff、boot_version 系列、build_version_record | src/mid/boot/，U2 已共享，APP 不依赖兄弟工程 |
| 原 boot_diag.* | tests/legacy_readonly/，只在历史只读角色 Host 回归用，不编入单目标写 Boot |
| 原构建脚本、make_projects.py | tools/prj/build/ 已统一构建检查，退休旧独立生成器 |
| 旧 config/ulp/config.h、evb_slot.sct、双目标 .uvprojx | 各自 PRJ v2 Kconfig、generated/、linker/、单目标 .uvprojx |
| 现有 README、BOOT-V1、BUILD-ARTIFACTS、VERSION-BUILD | 保留有效技术事实，更新现行路径和单目标说明，将旧目标/证据明确标注为历史 |
| 6 项测试入口和头引用 | 重定位到上述源和统一构建工具，保留原正负用例，追加第二 dispatcher 拒绝 |
| scripts/prebuild.py | 独立兼容修补，见下 |

关闭 Keil 后旧工程 XML 新增选源记录：read-only 多选 boot_protocol.c；Engineering 多选 boot_diag.c、evb_diag.c、boot_version.c、uds.c、uds_service22.c。精确备份了关 IDE 后的 XML，原始前像 sha256 8f1369b1f5fc072f9513f394650ef4acfe6b99d1ca32fcc490ed7794afd4313a。源码核对表明旧 Engineering 实际入口仍为 boot_protocol_init/request/poll，boot_diag_init/Uds_Run/Uds_Abort 只存在 #else 只读分支，未接入升级路径。五项新增源均保留在共享目录或历史 Host fixture，明确作为 U4–U6 输入，不删除或暗中启用双 dispatcher。

原厂 SDK（含 reg）142 文件逐字节相同。正式源码验证：74 项与候选摘要完全一致，双方 PRJ refresh 无待生成差异。保留 bootloader 0x00000000–0x00010000、APP 0x00010000–0x000EF800、版本记录偏置0x400、交接区0x1FFF03F8、MSP 0x2000F000；堆栈/堆与原 Keil 的 0x800/0x100 一致。

## 构建链修补

U3 初次真实构建复现 U2 合入清单缺失 scripts/prebuild.py：旧 live 只支持默认和 --export，而 U2 候选 hook 使用 --output-dir；BeforeMake 正确失败，不生成当次候选。此次只增加参数并将默认 output 取 args.output_dir or root，--export 原行为不变。固定 SOURCE_DATE_EPOCH，在完全隔离测试 Git 树中旧/新默认及 --export 的生成内容字节一致，--output-dir 则写指定角色目录。独立路径 SHA 前像 f722a3b82f0980bc05eebdd6e89bd1470781fa352d0918992197dda96ef88d98，候选 e1140c680d1f15ff5ff388560340b3c38c5651e25bfe469c8509ff229353c4f6。未触碰 SDK/reg 或产品行为。

## 正式合入后的离线验收

| 检查 | 结果 |
|---|---|
| Boot Host 既有回归 | 31/31 通过，含旧只读角色、NOR事务、版本记录、公共 UDS Owner 模型、产物失败门禁 |
| Bootloader AC6 6.24 Rebuild | 0 Error / 0 Warning，42672 B；ID 320B0ECE；CRC32 CD253E4C |
| APP AC6 6.24 Rebuild | 0 Error / 0 Warning，39544 B；ID 429252A1；CRC32 2765D33E |
| 真实 Keil AfterMake | 双方 AXF/HEX/MAP、版本、实际编译输入、BIN/SREC 验收；Boot SRAM 闭包 1608B/76 有界分支 |
| 双镜像配对 | CAN0 500000 bit/s，0x7E0/0x7E8；固定交接区、版本格式及共享输入吻合 |
| U2 已上板镜像对照 | 正式 Boot 35 字节、APP 36 字节不同，均仅相对镜像偏移 0x40C–0x42F 固定版本记录；其他字节全部相同 |
| 原厂与工作区 | SDK/reg 未变、74路径与冻结候选相符，两工程刷新无待更新 |

正式输出：

- project/bootloader/obj/bootloader/bootloader.hex，SHA256 efbc1a4147fdfe41178b4a0aeb8a1923cfec9b3c0e43132fe80c7878a23f0e1e
- project/bootloader/obj/bootloader/artifact/bootloader.bin，SHA256 0815731b0dcabffad8be389379efca92ca39261a5af0ca9b511abcd691ae9796
- project/app/obj/app/artifact/app.srec，SHA256 9e7617ec414970aaeb32ddbd1e3b8a377c8b818713e7be64502d28255c38c012
- project/app/obj/app/artifact/app.bin，SHA256 e85f6c4779284a5b676fafd88d7321d1ed3ccd3742adfc06dd857166f1e43dd0

各角色的 obj/<角色>/verification.json 及 artifact 清单记录实际本次构建；日志位于 U2/u3-live-bootloader.log、U2/u3-live-app.log，内部审查证据不混入源码。

## 台架与放行边界

U2 隔离候选完整升级实板 1/1；本轮 U3 正式组织的最后上板回归尚待板测记录。离线二进制等价不代替实际改版上板验证，不宣称已取得新的升级成功率或生产授权。Board 结果由主代理追加到此处。

## U3 现场实板回归（2026-12-30，PASS）

独立 CVM0146 EVB，J-Link 与 Kvaser CAN0（500 kbit/s，0x7E0/0x7E8）。先核查已安装的 U2 Boot/APP 3BAC1C98/DA2923B0 与提交记录，仅用 J-Link 安装迁移后的正式 Boot 320B0ECE（Bank 0，1 个受影响区间、43,008 B），核查原 U2 APP 及提交记录不变。由 **U2 APP DA2923B0** 发起一次 CAN 免按键下载，经过 10 02 → 7F 10 78 → 50 02 → 34/36/37 → 77 → 11 01/51 01 → 新 APP 启动，最终 软件身份为 Boot 320B0ECE、APP 429252A1（均为实际 ECU 查询所得构建 ID）。本轮未按 S2、未执行 DFlash 操作或全片擦除。

| 核验项目 | 实际证据 |
|---|---|
| 完整 CAN 升级 | 1/1 成功，155 块均获得正响应 |
| 已记录 CAN 帧 | 11,615，FC→CF 5,562 对 |
| FC→CF 软件日志间隔（最小 / 最大） | 1.6692 ms / 4.5052 ms |
| APP pending 至 Boot 50 02 | 44.0774 ms |
| 10 02 请求至 51 01 应答 | 16.9196604 s（约 16.92 s） |
| Boot 有效区域回读 | 42,672 B，SHA256 `0815731b0dcabffad8be389379efca92ca39261a5af0ca9b511abcd691ae9796`，与正式 BIN 一致且 CAN 阶段不变 |
| APP 有效区域回读 | 39,544 B，SHA256 `e85f6c4779284a5b676fafd88d7321d1ed3ccd3742adfc06dd857166f1e43dd0`，与正式 BIN 一致；独立 CRC32 `0x2765D33E` |
| 提交记录 | 在 0xEF800 回读首 16 B，`789a00003ed3652755464d31aab9b2ce`，与 APP 长度/CRC/提交标志一致 |
| 读回前后状态 | 安装前、安装后、升级后一致：CACHE_CTRL `0x000001C5`、SIM_FLASH `0x00000201`、FSTAT `0x00101280`。未观察到新增 ECC 异常 |

以上由第二审查独立读取实际日志、重算最终 Boot/APP 回读与正式产物 SHA256、重新统计 CAN 帧并核对三个阶段的身份和寄存器状态确认。软件时间戳不是物理总线捕获时延，本次没有直接逐时刻测量 Boot 写入阶段的 Cache/预取状态。

原始本机证据保留于 U3 独立台架记录目录：`result.json`、`can-trace.txt`、`before.log`、`installed.log`、`final.log`、`install-boot.log`，以及三阶段身份与 Boot/APP/元数据回读文件。为避免重现 U2 整片只读预检的 AHB ECC 标志异常，本轮只回读 Boot `[0x0,0xA6B0)`、APP `[0x10000,0x19A78)` 与提交描述符 `[0xEF800,0xEF810)`；未读取空白和非有效区域，不声明整片比较通过。

结论：U3 正式工程组织迁移的离线验收与本次跨版本实板兼容回归通过。该 1 次不等同连续多轮可靠性或量产放行；S2 恢复、故障注入、完整介质异常与 U4–U6 公共 UDS 功能变更仍须按各自范围验收。原项目此前 91 次、U2 1 次均不重复计为 U3 样本。
