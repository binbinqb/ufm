# UFM Keil 构建前后处理规范

**V0.3 · PRJ v3 输出目录统一 · 2026-12-30 · binbina**

适用范围：CVM0146 平台及后续所有 UFM Keil 产品工程。本文定义构建挂钩和交付产物约定。PRJ v3 三角色统一遵循[产品工程组织与生成规范](UFM产品工程组织与生成规范.md)；已验证的旧工程继续使用原构建入口，本次不迁移旧独立产品。

目录说明：v3 使用 `build/obj/` 保存原始编译产物、版本头及日志，使用 `build/artifact/` 保存后处理交付文件和核查结果。v1/v2 历史工程及其 `obj/<角色>/`、`obj/<角色>/artifact/` 等原有路径继续兼容，不混用两种布局。

## 1. 构建入口

每个正式 Keil 工程在 Build/Rebuild 时统一执行构建前版本生成。Bootloader 和可升级 APP 工程在成功编译、链接后执行相应产物后处理。只有构建与产物检查均成功才形成有效构建候选；实际产品交付还需满足独立的放行条件。

```mermaid
flowchart LR
  P["配置和 Git 基线"] --> BM["Before Build：prebuild"]
  BM --> V["version.h"]
  V --> C["AC6 编译/链接"]
  C --> AM["After Build：目标后处理"]
  AM --> CH["产物/清单验证"]
  CH --> R["通过构建检查的候选产物"]
```

| Keil 界面/工程 XML | 约定 |
|---|---|
| Before Build/Rebuild / BeforeMake | 运行同一份 scripts/prebuild.py 或其统一启动入口 |
| Before Compile / BeforeCompile | 不重复运行版本生成；避免单个源文件编译改变版本 |
| After Build/Rebuild / AfterMake | 仅对本次成功链接执行目标专属后处理 |
| 错误处理 | Python 非零退出将阻断后续正式交付，旧产物不可误当本次产物 |

## 2. Before Build 共用规范

用户已提供 `prebuild.py`，与仓库 `scripts/prebuild.py` 的现有职责一致。

- 读取当前 Git commit 的短/完整标识。PRJ v3 由 `tools/prj/build/build_hooks.py` 的 BeforeMake 入口调用 `scripts/prebuild.py --output-dir <本工程>/build/obj`，生成工程私有 `version.h`；配套 APP/Bootloader 同时生成固定位置的版本记录。旧 PRJ v2 配套工程仍使用 `obj/<角色>`，旧普通工程默认生成仓库根目录 `version.h`、`--export` 按既有约定。此处不承诺同一工程并行构建互斥。
- 保留现有 `CONFIG_VERSION_INT`、`CONFIG_VERSION_GIT`、`CONFIG_VERSION` 使用合同，使用 `SOURCE_DATE_EPOCH` 时可复现同批 UTC 时间。
- 工程路径以仓库/工程位置为基础解析，不依赖某台电脑绝对路径或复制脚本。
- 正式交付必须关联实际源版本及配置，未提交的修改不能伪称洁净发布；调试版本可以单独记录本机工作区状态。
- 批量构建统一时间参数；共享生成头需要明确顺序或独立输出避免并发覆盖。保持现有消费者兼容，若调整生成位置先进行旧产品回归。
- 编译后生成的身份/版本信息与最终产物清单一致。协议角色版本、实际软件构建版本应分别定义。

## 3. After Build 按 Target 分工

| 工程/Target | 后处理职责 | 正式输出 |
|---|---|---|
| Standalone 单 Target（PRJ v3） | 检查本次真实链接输出，不生成虚构的升级包 | `build/obj/<工程名>.{axf,hex,map}`、`build/artifact/verification.json` |
| Bootloader 单 Target（PRJ v3） | 检查槽位、向量、交接区、版本记录、已验证的 SRAM Flash 命令路径和链接范围；保留受既有准入限制的 APP 槽升级能力 | `build/artifact/` 下 `bootloader.bin`、`bootloader.srec`、`manifest.json`、`verification.json` |
| APP 单 Target（PRJ v3） | 读取本次 AXF/MAP/HEX、检查布局与向量、版本记录及禁写边界，填充、生成 CRC、规范化地址记录 | `build/artifact/` 下 `app.bin`、`app.srec`、`manifest.json`、`verification.json` |
| 双镜像配对（离线） | 独立复核双方清单和原始编译产物摘要、布局、交接区、共享协议配置；不要求两个构建 ID 相同 | `tools/prj/build/check_pair.py` 检查结果；不生成烧录授权 |
| 独立 Flash Driver（延期） | 将来确有需求时单独定义生成、校验、兼容信息与执行许可 | 拟输出独立 `flash_driver.srec` 及元信息；当前尚未实现 |

v3 的 AXF/HEX/MAP 按实际工程名生成在 `build/obj/` 下，APP、Bootloader 的 BIN/SREC 固定为角色名称，以兼容现有上位机。旧 v2 APP 的 `manifest.json`、Boot 的 `boot-verification.json` 仍位于 `obj/<角色>/artifact/`；`verification.json` 位于 `obj/<角色>/`。配对工具同时支持两种输出布局。

原始 HEX/AXF/MAP 保留为构建调试和链接证据；**SREC（Motorola S-record）为本期升级交付入口**，而非只改文件后缀。需要 BIN/HEX 时，可由同一规范导出辅助验证文件，不维护三套不同 CRC 或填充逻辑。

配套 APP、Bootloader 各自使用一个正式 Keil Target。两者在 AfterMake 调用同一套 `tools/prj/build/build_hooks.py` 检查本轮产物，并分别按固定角色输出；Boot 保留现有受限台架升级路径，不生成第二个只读目标，不把工程验证镜像冒称量产授权制造物。两个 ECU 运行映像仍是 APP/Boot；独立 Flash Driver 是延期的额外维修产物，将来应从独立生成目标的经审链接产物导出，另行评审并接入发布组合。

## 4. 放行与异常

- SREC 要有合法记录长度、地址、校验和及结束语义；规范化数据的镜像长度、角色及 CRC 与清单一致，禁止重叠和非法跨区数据。
- APP 空洞与编程粒度的处理规则只维护一份，Build 后处理和上位机独立解析应得到一致镜像。保持已评审的 UFM V1 逻辑长度规则，其他 OEM 的固定槽格式另行评审。
- 清单与产物同批次发布，不能把旧工程输出拿来拼接。BeforeMake 先使本次目标旧成功标记失效；后处理失败、产物缺失、版本不匹配、地址/layout 不合法一律不放行。
- 已有工程迁移输出目录时，核对个人 `uvoptx` 的 ListingPath 等路径字段。若 MAP 等实际输出仍落在旧目录，AfterMake 应拒绝发布；先备份个人配置，再只更新相关路径字段并重新构建，不修改用户调试及界面设置，不提交个人配置。严禁复制旧 MAP 或补造产物绕过门禁。
- 配对检查是离线兼容性校验，不验证实际板上镜像、设备身份或刷写授权；量产发布与独立 Flash Driver 的发布组合仍需另行验收。
- 生成驱动镜像不等于批准目标执行；可信来源、独立许可、限定的操作边界以及芯片物理行为尚需验证。CRC仅检错。
- APP 交付文件不提前提交目标上的有效标志；Boot 在真实介质完整性检查之后决定启动资格。
- 产生的 Boot/APP BIN、SREC、清单与日志存放到各工程受控输出目录，未来独立驱动同样适用；源代码和脚本可入库，默认不提交本机生成物、密钥及原始设备记录。

## 5. 当前核对与迁移

现有 CVM0146 主模板继续使用 `scripts/prebuild.py`。U3 已将正式 APP 与 Bootloader 迁移至 PRJ v2 目录、各自单 Target，并实际使用共用 BeforeMake/AfterMake 完成 AC6 编译、产物检查和双镜像离线配对；独立 EVB 完成一次跨版本 APP CAN 升级回归。该证据不等同量产发布。

PRJ v3 已正式迁移 APP 与 Bootloader，均完成真实 AC6 构建（0 错误、0 警告）、独立审查及离线产物验证；新建 Standalone v3 也已在隔离工程完成真实构建。正式 APP 为 40,952 B（ID 5F5DB305），Boot 为 46,440 B（ID D9B0DEE0），配对结果为 CAN0、500 kbit/s、0x7E0/0x7E8，现有上位机 APP 清单解析通过。迁移时发现个人 Keil 设置将 MAP 导向旧目录，AfterMake 正确拒绝发布；备份个人配置并只修正路径后重建成功。v3 尚未进行新一轮实板验证，不能将 U3/U6 旧版实板证据代替 v3 验收。旧独立产品当前不迁移。

后续维护继续统一版本引用、保持 APP/Boot 产物规范及生成工程回归。独立 Driver 和相应发布组合、上位机双产物解析、执行许可及其硬件证据待产品需求触发后单独实施。具体架构与实施边界见 [APP与Bootloader完整UDS集成设计](../03-框架设计/通信层/APP与Bootloader完整UDS集成设计.md)。

