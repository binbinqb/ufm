# U5 · APP 编程会话交接验收（隔离候选）

状态：Host、两角色 AC6 构建和离线配对已完成；正式合入、双独立审查及实板由主任务管理。  
作者：binbina　日期：2026-12-30

## 1. 设计边界

APP 仅将现有已实板验证的物理 10 02 转入 U4 公共单作业。原 APP 22 只读 DID、Boot 版本可用及 BOOT_HANDOFF_AVAILABLE 的启动门槛不变。APP 不进入实际编程会话、不提供 34/36/37、不会新增 SID 或权限。Boot 的 Flash 事务、S2 救援、Cache/PFlash 预取、ECC、256 B 粒度、日志不动。SDK/reg 不动。

```mermaid
flowchart TD
  A[APP 启动: 已验证 Boot record + 交接 AVAILABLE] --> B[注册共享 10 02 入口]
  B --> C[物理 10 02 / exact length]
  C --> D[Uds_JobBegin 保留唯一原始请求]
  D --> E[Uds_Run / 7F 10 78]
  E --> F{发送接收?}
  F -->|已知未接收 BUSY| D
  F -->|错误或超时| X[取消作业 / 不写交接标记]
  F -->|接收 OK| G[同步确认 TX0，期间无其他 RX/Poll/TX]
  G -->|未确认| X
  G -->|确认| H[Boot handoff + DSB + NVIC_SystemReset]
  H --> I[原 Boot 编程协议 50 02]
  X --> J[清除忙期硬件 RX]
```

共享核心不认定 ISO-TP 接受为实际 CAN 发送完成。产品 APP 的 submitted hook 与接受事件处于同一调用栈，通过现有 evb_link_confirm_tx 检查 TX0；只有真实确认后才调用 main 的原交接函数。系统复位正常不返回；若 callback 意外返回，作业按失败取消，不重复提交 78。维护角色注册要求由 APP 之前的启动门槛决定；这不是量产鉴权。

原始 RX 在 Uds_JobActive 时走 CAN_IOCTL_FLUSH_RX0，不传入 ISO-TP，从而避免忙期 FF 触发 FC 抢占 TX0。取消也清已有硬件 RX；若清除失败，当前启动永久撤销编程交接 callback，原 22 读服务仍可用。已提交帧不可撤回，不声称取消可回滚实际硬件。新请求允许在真实已清理的队列上按原启动条件再发起，不自动补发旧响应。

## 2. 文件与所有权

| 路径 | 职责 |
|---|---|
| src/mid/uds/user/uds_service10.c/.h | 新具名 UdsService10_DeferredProgramming；旧 SessionControl 完整保留 |
| src/boards/cvm0146_evb/diag/evb_diag.c/.h | 现有 22 binding 支持可选 job/config；legacy NULL/NULL |
| src/boards/cvm0146_evb/diag/evb_link.c/.h | 新的硬件 RX discard 接口，只调用现有 CAN ioctl |
| project/app/src/main.c | 原硬件初始化与复位路径；按 job active 决定 RX 处理 |
| project/app/src/diag/app_diag.c/.h | 静态服务表、单作业产品回调，移除旧 requested |
| templates/cvm0146_app/v2/src/main.c、src/diag/app_diag.c/.h | 与正式 APP 源同步 |
| tools/prj/catalog/cvm0146/paired.json | APP 编译引入真实 uds_service10.c |
| project/app/app.uvprojx、generated/prj/manifest.json | PRJ 正式 refresh 更新的 2 个生成文件；Boot refresh 无变化 |
| project/bootloader/tests/test_evb_diag.c、test_boot_version.py、legacy_readonly/boot_diag.c | 真实共享栈 Host 验证，旧只读 Boot fixture 继续使用 NULL job |

共 18 个路径。逐文件前像及候选 SHA256 见同目录 u5-file-manifest.json。整个候选位于独立 U5 候选工作树，正式工作区未由本候选任务修改；板、Git 未操作。

## 3. 验收证据

- 原 Boot/APP Host 测试 31/31 通过；延伸角色真实 Uds/IsoTp/10/22 验证：物理 10 02、BUSY 一毫秒后的重试、真实发送错误、确认失败、活动作业 Abort、RX discard 失败闭锁、禁止 10 82/10 03/错误长度/功能寻址，且旧 DID/只读角色仍保持。Host fake 只证明提交和确认/复位 callback 顺序，不证明真实 TX 硬件或实际软件复位。
- APP AC6 Rebuild 0 错 0 警，40952 B，build 70C572A7，CRC b1ebb86b，BIN SHA256 37fac012df0c947d5a04d56f1d2d98e2985503656641bd93cfc581a5e2d2b3ea。相对 U4 +328 B ROM、+40 B RAM。
- Boot AC6 Rebuild 0 错 0 警，42672 B，build 7AB3BDDB，CRC cd253e4c，BIN SHA256 fa3783b537188752f130e1a9465b7a8bed26db28e990471e917c0a53a1e1992b。与 U4 Boot 比较仅固定版本记录 0x40C–0x42F 区间 36 字节不同，其余完全一致。
- 两真实构建离线配对通过，CAN0 500000 bit/s、7E0/7E8，交接地址/版本布局/共享输入一致。
- 真实构建日志 `u5-final-app.log`、`u5-final-bootloader.log`（本机独立证据）；候选各 obj/<target>/verification.json 为实际产物报告。

## 4. 上板边界

板测只需实际正常 APP -> Boot -> APP 完整升级一次：观察 APP 10 02 / 7F 10 78 / Boot 50 02 自动复位交接，仍无需 S2；旧 Boot 34/36/37/11 01 及新 APP 版本读取不变。此文档不把 Host、编译或离线配对当作实板通过。失败时保留原件和真实日志，不自动扩大试验范围。

## 5. 正式合入与实板验收（2026-12-30）

本节更新前述候选稿的未合入、待实板状态：U5 已正式合入，双独立审查均放行。独立复核冻结清单 18/18 个候选 SHA256 和合入前备份 SHA256，均一致；142 个原厂 SDK/reg 文件未改动。正式工程 Host 31/31 通过，APP 与 Bootloader 均实际 AC6 Rebuild 0 Error、0 Warning。以下以正式构建产物为准，前文候选构建标识仅用于历史追溯。

| 正式产物 | Build ID | 有效长度 | CRC32 | BIN SHA256 |
|---|---|---:|---|---|
| APP | FB246229 | 40952 B | B1EBB86B | `1d87658bc6bae7297724f33ed43d55f26b646c3a01eedd54c09d283fd5d23750` |
| Bootloader | BA9BC50D | 42672 B | CD253E4C | `19593ba77871ea3899e73e424fbdc447be78a67e44ba4f8ab1d3b6b9ad19bd54` |

正式构建证据：同目录 `live-host.log`、`live-app.log`、`live-bootloader.log`、两份 `live-*-verification.json`。验证清单记录真实构建输入及 dirty 快照，不把构建标识等同于 Git HEAD 或发布授权。

### 5.1 两次定向实板升级

独立 CVM0146 EVB，CAN0 500 kbit/s（7E0/7E8）。先用 J-Link 安装正式 Bootloader（受影响范围 43008 B），读回其有效镜像与正式 BIN 一致；原 U3 APP 的 39544 B 有效镜像与 16 B 元数据均保持原样。再由现存 U3 APP 发起 CAN 升级以安装 U5 APP，随后由新 U5 APP 自身再发起一次完整升级，专门验证公共 0x10 job 的交接路径。两轮均未按 S2、未写 DFlash。

| 指标 | 第一轮：安装 U5 APP | 第二轮：U5 APP 主动发起 |
|---|---:|---:|
| 起始 APP build | 429252A1 | FB246229 |
| 升级后 APP build | FB246229 | FB246229 |
| CAN 日志帧 | 12027 | 12027 |
| TransferData 块 | 160 | 160 |
| FC→CF 样本数 | 5760 | 5760 |
| FC→CF 最小 / 最大 | 1.6480 / 4.3782 ms | 1.6763 / 4.5792 ms |
| APP 78→Boot 50 02 | 44.3845 ms | 44.5634 ms |
| 10 02 发送→51 01 接收 | 18.0926 s | 17.8949 s |
| 结果 | PASS | PASS |

实际 CAN 抓包均可独立确认 `10 02 → 7F 10 78 → 50 02 00 32 01 F4`，以及末尾 `37 B1 EB B8 6B → 77 → 11 01 → 51 01`；升级后再次查询身份与实际读回验证通过。第二轮证明新版 APP 公共服务入口可以自主触发原 Boot 编程链，没有将仅安装 U5 APP 的第一轮误当作 U5 主动发起证据。

### 5.2 有效区域、元数据及 ECC

- 两轮 CAN 前后 Boot 有效 42672 B 内容完全相同；两轮最终 APP 有效 40952 B 内容与正式 APP BIN SHA256 完全相同。
- 两轮最终 16 B 提交元数据均为 `F8 9F 00 00 6B B8 EB B1 55 46 4D 31 AA B9 B2 CE`；独立按小端解析得到长度 40952、CRC32 B1EBB86B，与实际 APP 镜像重新计算的 CRC 一致。
- 两轮前后、有效区域读回前后均观测到 CACHE_CTRL=0x000001C5、SIM_FLASH=0x00000201、FSTAT=0x00101280，未发现新增 ECC 异常。仅验证有效 Boot/APP 镜像与 16 B 元数据；未读空白/未使用区域，不作全片逐字节一致、掉电恢复、长周期或量产可靠性结论。

原始测试证据保留于本机 U5 独立台架记录目录（总结果 `result.json`、两轮 `can-trace.txt`、读回 BIN 和 J-Link 日志），仅作为本次独立台架验收依据，不随公开源码提交原始设备日志。结论：U5 功能与本次实物交接验收通过，可进入 U6；故障条件仍以 Host 验证证据为限，不扩大写入权限。
