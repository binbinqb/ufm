# BL01：独立 APP / Boot 编译产物候选

> 历史 BL01/BL02 基线；旧目标与路径描述仅用于追踪原验收过程。U3 的现行构建入口、产物及配对见 [README.md](README.md)。每个工程一个目标，共同脚本在 tools/prj/build/。

适用独立 CVM0146 EVB，非量产/实车升级放行。沿用现有两个 Keil 工程、原厂 SDK/reg、只读诊断和单 APP 布局。

## 构建动作

- 以当前 Git 工作树为基线选定目标，使用 Rebuild（而非依赖前一轮的增量产物）。
- BeforeMake 调用项目薄包装，先撤销该目标旧候选清单，再运行原仓库的 `scripts/prebuild.py`，生成 `version.h`，记录当前源码快照和构建时点。Git 不可用时拒绝构建候选；不需要为独立项目另写版本算法。
- AfterMake 对 APP 和默认只读 Boot 分别核验本轮新鲜的 AXF、MAP、HEX。校验槽范围、向量及实际 Reset_Handler 数据、编译后诊断/擦写符号边界。AC6 MAP 的原始装载区长度须与未作尾部对齐的 HEX 实际地址跨度精确相同。选中同一 AC6 的 fromelf 从 AXF 重导 HEX，必须与 Keil 本轮 HEX 完全相等，并与 MAP 核对关键符号；不将随意组合的输入当成产物。
- APP 生成 `obj/app/artifact/app.bin`、`app.srec` 和 `manifest.json`；默认 Boot 生成单独 `obj/bootloader/artifact/bootloader.bin`、`bootloader.srec` 和制造用途清单。二者不可混作 APP 输入。
- 按已定义 APP 有效长度、0xFF 空洞和 8-byte phrase 填充规范化，输出 S0、S3 数据、S7 结束记录。S7 仅用于核验 Reset 向量，不赋予执行权；独立解析 SREC 后逐字节与 BIN 核对。APP 产物不包含 Boot/元数据。清单记录各文件 SHA、规范化镜像 CRC32/SHA、构建源快照及输入文件哈希，最后发布清单。只读角色均无写入授权；CRC 和哈希不是认证。
- 失败、缺少/过期输入或源快照改变时不得生成已确认清单。旧数据文件可供故障排查，不代表当前有效候选。实际停编/报错行为还需真实 Keil 入口验收，不能仅由 XML 推断。

源标识包括 Git HEAD、已跟踪文件的实际工作树内容与非忽略新增文件内容摘要（包括 Git 隐藏变更；原始字节变化可能使 Windows 换行转换也被标记为 dirty）；未提交候选显式标记 dirty。版本头哈希是生成事实。BL02 固定只读版本记录的布局、实际构建与查询边界见 [版本记录设计](VERSION-BUILD.md)；不能由本清单推断已经烧入 MCU。

## FlashDriver 独立产物边界

原厂指南要求 FlashDriver 另生成及处理。工程候选仍保持已有固定 RAM 执行代码，BL01 尚未完成可独立确认的 FlashDriver 产物合同、兼容清单和生成放行；不提供 FlashDriver SREC，不提供未认证 RAM 代码加载、地址选择、执行或扩大写入权限。默认只读 Boot 和 APP 不含可调用编程路径。现有工程候选的物理许可和单槽范围不变。该缺口不以 APP SREC 通过冒充完成。

## 离线验证

```powershell
python project/bootloader/tests/test_artifact_package.py
```

测试使用合成 HEX/MAP 输入，不是 ARM 实板、Keil 链接或真实镜像。覆盖重复生成一致性、非法记录/向量/地址、错角色、编程符号、重复/未知清单字段、错误文件、预处理失败及过期输入等。另记录真实 AC6 Rebuild 钩子证据后，仍需独立实板批准才能证明介质、ECC、缓存和升级时序。

Boot 两个目标均使用受限的 RAM 命令区。只读 Boot 需要 Read1s 和 CheckPhrase，AfterMake 也检查其 RAM 反汇编和边界。工程版改用 ProgramSection，并禁止链接 ProgramPhrase。链接检查仍需覆盖只读目标中不得出现的擦除及编程符号。
