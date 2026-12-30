# U2 · PRJ 配套工程 CVM0146 EVB 实板验收

**V0.1 · 隔离台架验证记录 · 2026-12-30 · binbina**

## 1. 验收范围和结论

本次针对 U2 冻结的 PRJ v2 配套工程 `PilotBoot` 与 `PilotApp`，保留原 CAN 升级事务与 Flash 操作、256 B 编程粒度、ECC 检查以及 Cache/PFlash 预取策略，验证旧 APP 发起免按键升级、候选 Boot 安装、候选 APP 完整下载、提交与复位启动。台架为独立 CVM0146 EVB，使用 J-Link/SWD 与 Kvaser CAN0、500 kbit/s、物理诊断 ID 0x7E0/0x7E8；本次不涉及正式工程迁移。

**结论：有效区域回读验证通过；完成一次 APP CAN 升级（1/1），升级及有界复核期间未观察到新的 ECC 异常。** 第一轮全片只读预检出现 AHB ECC 标志，不能称为整片无 ECC，也不计为一次升级失败（当时尚未刷写）。本次不是连续多轮可靠性验证，不证明未使用 Flash 区状态、实车行为、量产授权或其他硬件配置。

## 2. 冻结镜像与实际流程

来源为 U2 冻结清单 `../U2/u2-file-manifest.json` 及 `../U2/u2-final-PilotBoot.log`、`../U2/u2-final-PilotApp.log`。两目标 AC6 Rebuild 均 0 错误、0 警告。

| 镜像 | 构建标识 | 逻辑长度 | SHA-256 |
|---|---|---:|---|
| PilotBoot（Boot） | 3BAC1C98 | 42,672 B | `7a28b84c099c01023e3557bf1c11e98f91d98324840b5aecbb7186fc101cbd8b` |
| PilotApp（APP） | DA2923B0 | 39,544 B | `3b0628e2c607a916da29a886e06753998c847b6b5e93bb1483ed1f5314d78ab5` |

独立复核已保存的 Boot/APP 回读字节与上述 BIN 摘要完全一致，并重新统计 CAN 日志、检查初始与安装后的 APP、元数据一致性。

```mermaid
flowchart TD
    A["旧 Boot 91D6E4A2 / 旧 APP 2005CA13"] --> B["仅 J-Link 安装 PilotBoot"]
    B --> C["核对 Boot=3BAC1C98；旧 APP 及提交记录不变"]
    C --> D["旧 APP 发起 10 02；pending 后 Boot 响应"]
    D --> E["CAN 完整 APP 升级：155 块"]
    E --> F["77 提交完成；11 01 / 51 01 复位"]
    F --> G["新 APP DA2923B0 启动；Boot 身份不变"]
    G --> H["有界回读、比较 CRC/字节并核对 ECC/Cache"]
```

J-Link 安装日志仅报告 Bank 0、1 个受影响区间（43,008 B）；未报告 Bank 1 操作。随后通过 CAN 升级 APP，安装后到最终的 Boot 有效镜像逐字节一致。上述局部比对不等同于对未读取区间作全片不变断言。

## 3. 台架证据

| 项目 | 实际结果 |
|---|---|
| CAN 日志总帧数 | 11,615 |
| 完整数据块 / 0x76 正响应 | 155 |
| FC→CF 样本数 | 5,562 对 |
| FC→CF 软件日志间隔最小 / 最大 | 1.6632 ms / 5.7452 ms |
| APP pending 响应到 Boot 正响应 | 44.2042 ms |
| 10 02 请求至 51 01 复位应答 | 16.4495798 s |
| APP 内容 CRC32 | `0x2765D33E` |
| 提交描述符 | `789a00003ed3652755464d31aab9b2ce`（长度与 CRC32 重新计算相符） |
| 最终启动身份 | Boot `3BAC1C98`；APP `DA2923B0` |

时延按 CAN 收发记录的单调软件时间戳计算，不是示波器测得的总线物理延迟；也不包含 J-Link 安装和测试准备时间。未在记录中发现 CAN_ERR/ERROR 标记，不据此推断全部底层物理错误均可观测。

### 3.1 有界回读范围

| 读回起点（含） | 长度 | 用途 |
|---|---:|---|
| `0x00000000` | 42,672 B | Boot 有效逻辑镜像 |
| `0x00010000` | 39,544 B | APP 有效逻辑镜像 |
| `0x000EF800` | 16 B | APP 提交描述符 |

`bounded-recheck/before.log`、`installed.log`、`final.log` 在每次读取前后分别确认 CACHE_CTRL=`0x000001C5`、SIM_FLASH=`0x00000201`、FSTAT=`0x00101280`。结果支持 APP 启动后 Cache 与 PFlash 预取恢复、已检查的有效区域回读未出现新的 ECC 标志。Boot 写入期间的 Cache/预取状态并未逐时刻采样，其操作策略仍由冻结源码及前次测试作为依据。

### 3.2 首次预检异常与处理

首次在尚未执行任何写入前，使用 J-Link 全片 1 MiB 只读预检，FSTAT 由 `0x00101280` 变为 `0x03101280`；脚本因健康判据无法满足而停止（`before.log`、`inspect-failed.txt`）。这是全片读取过程中观察到的 AHB ECC 异常，不能从日志单独确定具体地址或证明已擦除区均有问题。

之后执行正常复位，不手动清寄存器或读空白区，只从已知有效 Boot、APP 和提交描述符读取有界范围并复核健康状态，再安装候选 Boot 和执行一次 APP CAN 下载。该次完成的回读与传输通过，不把首次异常抹去或算作一次已完成的升级。

## 4. 证据索引与后续放行边界

- `bounded-recheck/result.json`：测试汇总；`can-trace.txt`：单轮传输原始日志。
- `bounded-recheck/*-identity.txt`：升级前、Boot 安装后、升级完成后的实际 ECU 身份。
- `bounded-recheck/{before,installed,final}.log`：有界读回及寄存器状态。
- `bounded-recheck/{before,installed,final}-{boot,app,meta}.bin`：三个阶段实际回读证据。
- `bounded-recheck/install-boot.log`：只安装候选 Boot 的 J-Link 记录。
- `before.log` 与 `inspect-failed.txt`：首次预检异常证据，保留但不应当作已验证全片镜像。

U2 当前只放行隔离工程生成与一次实板兼容回归。正式项目迁移 U3 必须继续按独立目标和产物检查重新验收；重复升级可靠性、完整 PFlash 未使用区域、异常掉电、编程鉴权及量产验证仍未由本轮证明。原有 91 次升级不能计入本候选的样本数。本文未收录台架设备序列号或原始设备日志；对外发布另行脱敏。
