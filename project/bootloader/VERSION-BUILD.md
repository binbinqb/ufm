# BL02：固定只读软件版本记录

> 历史 BL01/BL02 基线；旧目标与路径描述仅用于追踪原验收过程。U3 的现行构建入口、产物及配对见 [README.md](README.md)。每个工程一个目标，共同脚本在 tools/prj/build/。

适用 CVM0146 独立 EVB。版本查询不改变编程权限，不动作输出，不引入 DFlash 写入或 ROM Bootloader 假设。

## 生成与布局

现有 `scripts/prebuild.py` 继续生成通用版本头。BeforeMake 根据实际工作树内容、该版本头、选中的 AC6 编译器版本和目标角色派生32字节构建输入摘要；不将 Git HEAD 当作 dirty 工作树的完整身份，也不作为认证或签名。目标专属生成头位于对应 obj 目录，避免 APP、只读 Boot、工程候选混用。该派生头本身不循环纳入源摘要；AfterMake 根据构建前记录验证生成头没有变动、实际链接的版本数据和源快照匹配。

```text
每个独立镜像：0x400字节 vector window -> 固定64字节 Version reservation
                  -> 其他代码/只读数据 -> 链接范围终点
                    └─ UFVR 记录48字节，8字节对齐
```

C/Scatter 使用同一偏移和预留定义，各角色保留原槽边界、元数据、Flash擦写授权与启动栈契约。Reset入口在版本预留区域之后，APP链接有效长度包含版本记录，因此依然由 Boot 的完整镜像核验覆盖。生成镜像不包含或预造 Boot 提交标志。工程候选仍保持现有独立物理门、RAM命令路径，不新增下载驱动、写服务或自动升级.

48字节记录：Magic、格式/长度/角色、保留字段、语义版本、32字节构建摘要、CRC32。语义版本与短构建ID分开。CRC仅检查损坏。

## 读取和状态

- APP：查询自己实际链接的版本记录；读取已安装 Boot 时只访问 Boot 槽内固定48字节窗口。地址绝不由诊断请求给定。检查 Flash 装载完成、命令空闲及 AHB ECC 证据，按对齐字读取，不清错误、不发 Flash 指令。
- Boot：读取本镜像记录。S2恢复路径不冒险读取旧 APP；未完成完整资格确认则 APP 版本不可用。正常已验证 APP 按既有逻辑跳转。不能把没资格的镜像标成损坏或冒造版本。
- 版本解码对缺失、格式/角色错误、保留字段或CRC错误、空摘要明确拒绝；相应DID不可用时 NRC31。保留已有F189/F1A0原角色/状态合同，新增的软件版本和短Build ID为本例私有DID，不代表编程资格。
- 当已观察到 AHB ECC 异常时拒绝读取资格；同步总线故障/NMI/HardFault 情况的可恢复性尚无真实芯片证据。本版本候选不承诺任意损坏的 Boot 记录都能安全读出或返回 NRC31，上板前必须评审此异常路径。恢复措施和实板风险不得用 Host/链接证明替代。

## 验收

BeforeMake 由 Keil实际启动版本生成；AfterMake 对 APP/只读 Boot 用本轮 HEX/MAP/AXF和生成前预期记录核对布局、角色、内容、CRC、精确装载范围、源码和选中编译器重导，才发布 BL01 候选清单。工程候选仅生成对应 record 并独立构建、检查MAP/HEX，不启用实际驱动产物输出。记录的前4字节Build ID和整个镜像SHA均不是认证。实物是否安装本版本仍须通过实际DID查询确认；当前不用旧 F189 的固定角色格式冒充软件版本。

```powershell
python project/bootloader/tests/test_boot_version.py
python project/bootloader/tests/test_version_artifact.py
python project/bootloader/tests/test_artifact_package.py
```

独立实板验证前先完成 Host记录/只读诊断正负例、3个AC6目标、相邻区/符号/版本真实字节与工程候选原RAM命令闭包检查。不以通过编译作为可安全刷新判据。
