# PRJ v3 产品工程组织迁移验收

日期：2026-12-30　作者：binbina  
状态：隔离候选通过 Host、新建刷新和真实 AC6；正式合入及独立复核由主任务负责。未操作实板、未进入 Keil Debug。

## 1. 实施边界

本轮仅迁移实际 APP、Bootloader 两工程，更新 PRJ 生成器、相关测试及三角色 v3 模板。不修改 TurnLamp、EVB Body Demo、其他旧产品，SDK/reg（142 文件）逐字节不变。不新增协议服务、Flash Driver、抽象层或外设。v1/v2 模板及旧目录行为继续支持，刷新依据 project.json 的确切模板版本，不自动迁移。

~~~text
project/<name>/
  <name>.uvprojx, project.json, README.md, .gitignore
  board/board_bsp.c/h       实际板级准备
        boot_target.c/h 或 boot_version_target.c（角色专用实现）
  config/                  权威配置
  generated/               PRJ、CAN 各自拥有产物
  link/<name>.sct
  build/obj/                AXF/HEX/MAP、version.h、编译输入
  build/artifact/           配套 BIN/SREC/manifest/verification
  app/ 或 bootloader/      main、diag、upgrade 等实际业务
  tests/                    现有真实生产测试及历史 fixture
~~~

## 2. 真实模块分组

PRJ 原 Kconfig、模块清单、CAN manifest、配套角色选择规则先完成编译计划，再统一 path_groups 展示。按 CPU → Board → Drivers → Middleware → Libraries → Generated → 业务 → main 顺序，按实际路径组名，不扫描目录新增编译源。SDK 始终归 src/cpu/cvm0146/；driver 根文件归 src/drivers/，不捏造子目录；UDS stack/user 合并在 src/mid/uds/。每组非空、每个目标对象名唯一、main 独立。

| 正式候选 | 原/新 C/ASM 选源数 | 非空真实路径组 |
|---|---:|---:|
| APP | 64 → 65 | 16 |
| Boot | 69 → 70 | 17 |

仅新增实际 board_bsp.c 编译单元。旧所有 C/ASM 都保留，路径映射后的集合完全一致；defines 字符串、标准化后的 Include 顺序以及 SCT 全字节相同。私有业务与专用板级源除 main 的真实硬件准备段移入 BSP 外，逐字节不变。APP SystemInit 仍由 main 提供；Boot 仍由 system_cvm0146.o 提供。APP 原 Cache/预取恢复/时基/WDG/CAN准备搬入 BSP；Boot Mcu_Init→消费请求→读取S2→关闭Cache/预取→介质检查的顺序不变，产品准入、跳转、UDS和看门狗主循环保留 main。没有新硬件策略。

原正式 APP Keil XML 经用户 Debug 操作重新序列化；核对旧受管 SHA 15c2481e…及当前实际 9996f0c3…，剥去格式差异并恢复唯一字段 UpdateFlashBeforeDebugging 后 XML 树完全相同。经明确批准保留该值 **1**，显式登记在 v3 project.json 的 debug_update_flash 布尔值。其他用户字段不变；Boot 和新工程默认 0。原始完整 XML 保存在 app-original-pre-migration.uvprojx，未泛化跳过受管文件冲突。生成/打开工程不刷写；本轮只 Rebuild。

## 3. 构建与兼容

~~~mermaid
flowchart TD
 A["project.json 模板版本 / 角色"] --> B["同一 Kconfig+目录装配"]
 B --> C["v3 路径分组 + link/name.sct"]
 C --> D["BeforeBuild：build/obj/version.h / 真实快照"]
 D --> E["Keil AC6：AXF/HEX/MAP"]
 E --> F{"角色"}
 F -->|APP/Boot| G["真实角色符号、布局、AXF/HEX、版本证据"]
 G --> H["build/artifact/app.bin, app.srec 或 bootloader.bin, bootloader.srec, manifest, verification"]
 F -->|Standalone| I["实际原始输出布局+AXF/HEX证明"]
 I --> J["build/artifact/verification.json；无强制SREC"]
~~~

使用同一 build_hooks.py，v3 显式 --layout v3，旧 v2 无此参数时保持 obj/<role> 原位置及 Boot 的 boot-verification.json。v3 配对验证以 build/artifact 为明确入口，绑定本目录 verification.json + manifest.json 及同工程 build/obj 原始输出，不回退旧产物；还可用旧 v2 obj/<role> 入口。新版 raw AXF/HEX/MAP 文件名为真实工程名；配套交付物保持既有角色文件名 app.srec/app.bin（Boot 对应 bootloader.srec/bin），以满足上位机严格 release_manifest 合同。此处为对规范 <name>.srec 示例的兼容细化，不扩改上位机。Standalone 只发布实际 AXF/HEX/MAP 的检查报告，不冒充可升级镜像；新增外部 Flash Driver 尚未实现。

## 4. 验收证据

- 原 Boot/APP Host 32/32（真实 U6 静态六 SID、单作业、参考协议/介质差分保持）——boot-host.log。
- PRJ Host 26/26（原25仍按 v1/v2 测试，在新增1组测试中覆盖三角色 v3、手写文件保留、Debug显式配置、CanIf开关移出对应组、无空组/重复/绝对路径）——prj-host.log。
- 正规 PRJ 新建 V3PilotStandalone、V3PilotApp、V3PilotBoot 三个独立临时项目；正式两候选和三新工程均重复 refresh 无差异。测试产品不纳入集成清单。
- 实际 AC6 两迁移角色及新最小 Standalone 三次 Rebuild 均 0 Error / 0 Warning。
- Boot 真实 U6 符号门禁及 RAM 执行闭包 1608 B、76条有界分支均保持；APP 无 PFlash 编擦程序路径；正式候选配对 CAN0 500000 bit/s，0x7E0/0x7E8 通过。Standalone 仅实际 build/artifact/verification.json，无 SREC/BIN。
- 组排序以及 BSP 函数拆块使两 BIN 版本记录之外也有差异，不能声称与 U6 实板版本二进制等价。原代码职责、源选择、宏、包含顺序、SCT、真实符号与 Host 回归通过；若需要实板验收，按真实新配套镜像单轮验证，不由本任务自行操作。

| 角色 | 构建 ID | BIN 大小 | CRC32 | SHA256 |
|---|---|---:|---|---|
| Boot | D37646C8 | 46440 B（+40 B/U6） | fde4e7bc | 1f860c8edd68fa747c107f865665048db197dc5d2c50a12b02daf951a0fe9022 |
| APP | 018667D8 | 40952 B（不变） | 087df64a | dbd74ea0b4659ba2f3d1b4f06a933f6334a236f875674f7e77bb2dbe02ae2c85 |
| Standalone | 原始输出验证 | Code=2104 RO=1040 RW=0 ZI=3332 | 不生成镜像 | 见验证报告 |

APP Code38504、RO2344、RW84、ZI4896；Boot Code43956、RO2428、RW36、ZI4888，RAM 均与 U6 相同。三份 *-build.log、*-verification.json 为真实报告。GUI window_smoke.py 已调整新路径，本轮未额外启动可视窗口；WebApi 实际 Host 入口通过。

## 5. 文件交付及风险控制

完整清单 prj-v3-file-manifest.json：86 路径（48 新增、25 替换、13 删除）。13 个删除均明确对应同工程新路径的迁移（APP 4，Boot 9），其中 main 是硬件段拆分后的替代，其他移动文件逐字节保留。新增包括真实四个板级 BSP C/H、两角色新业务与链接路径、三全新 v3 模板、v3 忽略规则；替换包括两产品清单/XML、README、测试路径，PRJ 生成/构建/配对和测试/说明。每项有 before/after SHA256、action，移动项有 rename_from/rename_to。无项目之外的业务源码修改，无编译产物、临时试点目录进入清单。

### 角色文件名补充验收

独立审查发现已有上位机 release_manifest.py 严格绑定 app.srec/app.bin。最终复用原角色文件名，新增自定义工程名 CustomProduct 的原始 AXF/HEX/MAP 夹具实际走 package，再调用真实 verify_app_manifest 验字节，14/14 受影响的产物回归全部通过（含新测试）。之前的 U6 Host32 与 PRJ26 通过；C源未因命名修正改变，因此不重复整套C测试。

命名修复后的配对正式候选各一次最终AC6 Rebuild 0E/0W（最终ID见上表），配对通过，真实上位机 verify_app_manifest 又直接核对最终APP产物通过。两候选普通源码未因命名修复改变。


## 6. 正式工作区迁移与放行记录（2026-12-30）

### 6.1 用户工程个性化选项与正式迁移

- 在用户关闭 Keil 后再次检查原文件；APP 已保存的 Debug 下载选项为 true。Boot 原 XML 在关闭时也从 0 保存为 1，经前后 XML 规范化比较仅这一实质字段发生变化。两个正式工程的 v3 project.json 均保留 explicit debug_update_flash=true，生成 XML 与其一致。新建工程的模板默认仍为 false。
- 只协调这一配置，不改变 UDS 升级权限或烧录行为；普通 Build/Rebuild 不进入 Debug。原工程 .uvprojx、个人 .uvoptx/.uvguix 均有备份或原处保留。
- 最终双审清单共 86 项（48 新增、25 替换、13 精确迁移移除），SHA256 为 4f1659ff6f7cecb225beefa0314fed8e9771181fdfef8cdc13fae7ffbe6813c9；逐项原文件及候选 hash 一致后才合入。原 obj 输出整个移入独立备份，不删除历史验收产物。
- 首次正式 Rebuild 链接均成功，但既有用户 .uvoptx 中 ListingPath 指向旧 .\obj\app\ / .\obj\bootloader\，使新的 MAP 写在旧路径。AfterBuild 正确拒绝生成交付清单。备份个人设置后仅将两份 .uvoptx 的唯一 ListingPath 改为 .\build\obj\，独立 XML 对比证明其余调试设置未变。首轮错误日志与 MAP 保留，不复制旧 MAP 绕过门禁。个人 optx 不纳入版本控制。
- 再次正式 Rebuild 采用新的实际链接产物完成门禁，两工程均 0 Error / 0 Warning，无旧 obj 目录，普通 PRJ refresh 均零变化，最终 86 文件 hash 逐项核对通过。

### 6.2 正式构建结果（当前交付物）

| 角色 | 构建 ID | BIN 字节 | CRC32 | SHA256 |
|---|---|---:|---|---|
| Bootloader | D9B0DEE0 | 46440 | fde4e7bc | 5a278bf6a501de62c164f79196c19cd6523c365195bf8d53a128c4feaf7a6b6f |
| APP | 5F5DB305 | 40952 | 087df64a | 8b44d01a4f34b0e00a8b3c1c330cc730e667986c6094e6c0762012ff6b33ac5b |

- 两个正式目标实际 Code/RO/RW/ZI 与隔离候选相同；Boot RAM 执行闭包 1608B / 76 限界分支，角色及固定版本记录、真实 AC6 AXF/HEX/MAP 联合检查通过。
- 重新计算两角色 source_identity 与 verification.json 相符；对比冻结隔离候选，每个正式 BIN 仅固定版本区中 36 个字节变化，其余完全相同。此结论只表示正式与 v3 候选等价，不表示 v3 与旧 U6 镜像逐字节等价。
- 双角色配对通过：CAN0 500000 bit/s、物理 0x7E0/0x7E8、handoff/版本和共同输入 hash 一致。实际旧上位机 verify_app_manifest 验证正式 app.srec、app.bin 与 manifest.json 三者一致。此为离线放行证据，不是台架认证。
- 正式交付路径：project/app/build/artifact/app.srec 和 project/bootloader/build/artifact/bootloader.srec；各自同目录 manifest.json / verification.json / BIN；AXF/HEX/MAP 在各自 build/obj。外部 Flash Driver 仍未实现，不生成假文件。
- 证据在本地独立迁移工作区中保留（live-app-build.log / live-bootloader-build.log、对应 live-*-verification.json、原/新清单及 integration-originals/）。本次不进行 Git 提交或推送，不修改其它产品、SDK/reg 或板上程序。

### 6.3 验收边界

代码组织、三角色 PRJ 生成、正式两工程真实构建、离线配对、生成物及旧上位机格式预检已通过；旧 U6 升级流程未改。v3 正式固件尚未实板运行/升级，后续可在实际需要时安排一轮独立 EVB 验证，不将 Host 或构建结果写成实板通过。
