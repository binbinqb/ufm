# UFM CAN Bootloader 构建、版本记录与产物放行

V1.0 · 2026-12-29 · binbina

## 1. 定位

CVM0146 单槽汽车独立 EVB 中，Boot 与 APP 是两个独立 Keil/AC6 工程、共用协议栈及版本记录编码；不是把所有服务都打开。默认 Boot 只读，工程编程候选独立。本文描述 BL01、BL02 已实现边界；真实在线刷写、外部 FlashDriver 的可信执行、正式产品授权仍属后续工作。

## 2. 正常构建和数据流

```mermaid
flowchart TD
  A[Keil BeforeMake] --> B[现有 prebuild.py]
  B --> C[源文件实际内容 / version.h / 工具链身份]
  C --> D[每个目标专属只读版本记录]
  D --> E[AC6 独立编译链接]
  E --> F[AXF / MAP / HEX]
  F --> G[同一 fromelf 重导及装载区一致性检查]
  G --> H{目标与版本记录均合法?}
  H -->|APP| I[规范 APP SREC / BIN / 单产物清单]
  H -->|默认Boot| J[制造镜像及清单]
  H -->|失败| K[不发布清单]
  I --> L[PySide6 离线核验]
```

- Keil 的 BeforeMake 调已有 version 生成，不复制 Git 版本逻辑；目标前处理撤销旧候选清单。工程版同样进行 BeforeMake，尚无外部 Driver AfterMake。
- AfterMake 验证本轮文件、实际 AXF 重导结果、MAP 装载区与 HEX 范围；APP 以 FF 补洞、对齐原介质 phrase，独立 SREC/BIN 回读。任何失败均不产生可用新清单。
- 构建身份包含实际跟踪与非忽略输入文件、生成版本头和选定工具链信息；Git commit 是独立的来源记录。隐藏 Git 标记不能让实际改动消失。当前验证基于同一固定 AC6 工具链，不承诺构建期间任意切换工具链的身份一致性。
- 清单是完整性与构建追踪证据，不是来源认证或编程权限。默认 Boot 不接收外部 Driver 代码。

## 3. 版本记录和读取职责

```mermaid
flowchart LR
  B[Boot 固定只读 ROM 记录] --> BR[Boot 自身版本 DID]
  B -->|匹配Boot正常交接、已知良好介质| AR[APP 受限只读快照]
  A[APP 固定只读 ROM 记录] --> AR
  BR --> U[共享 UDS 0x22]
  AR --> U
  U --> P[上位机分别显示 Boot / APP 版本]
```

每个镜像相对槽基址 0x400 保留 64 B，实际记录 48 B。记录包含 magic、格式、软件版本、角色、构建源摘要及校验字段；C/链接/产物验证共享布局契约。读者不接受诊断请求传入的任意地址。角色、长度或内容不合法时不发布版本，缺失返回 NRC31。

| 私有 DID | 语义 |
|---|---|
| F1B0 | Boot 软件版本 |
| F1B1 | APP 软件版本 |
| F1B2 | Boot 构建短标识 |
| F1B3 | APP 构建短标识 |
| F189 / F1A0 | 既有身份/协议与状态合同，不改语义 |

APP 通过固定、只读、有界 Flash 快照读取已安装 Boot 记录，不向 DFlash 写重复版本，不依赖 RAM 在复位后保持。当前 APP 工程只适用于匹配 Boot 正常交接的独立 EVB；不能单独烧录或搭配任意旧 Boot 后声称支持跨读。已知良好介质下读取前后检查状态，但同步 ECC 总线异常可能先于软件检查发生；任意损坏场景的恢复未验，未来产品未证明交接与介质条件时应保持跨读不可用。

## 4. 失败语义与防错

| 情形 | 行为 |
|---|---|
| 前处理失败 | Keil 停止编译，旧清单失效 |
| 后处理失败 | 目标构建报告失败，不发布清单 |
| AXF/HEX 不匹配、MAP footprint 不同 | 拒绝 |
| 不完整或错误角色版本记录 | 不发布版本 |
| 旧 ECU 没有私有版本 DID | 上位机显示不可用 |
| 文件 SHA/CRC 合法但来源未经授权 | 不授予真实写或执行资格 |

## 5. 证据和后续

已完成构建钩子、固定记录、只读 DID 和正常系统复位后的实板 Boot→APP 正向交接。未完成真实 CAN 在线升级、外部 Driver 下载执行、物理断电故障和异常 ECC 验证。

具体实现入口：[构建产物](../../../project/bootloader/BUILD-ARTIFACTS.md)、[版本记录](../../../project/bootloader/VERSION-BUILD.md)、[上位机设计](UFM%20CAN%20Bootloader上位机设计-V0.2.md)。验收见 [BL01-BL02 构建与版本实板验收](../../07-评审与验证/通信验收/BL01-BL02-构建与版本实板验收.md)。
