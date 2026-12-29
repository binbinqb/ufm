# CVM0146 单槽 APP 示例

`app.uvprojx` 用 Arm Compiler 6 将 APP 独立链接到 `0x10000`。它由相匹配的 Boot 跳转启动，不从地址零独立上电。协议走 UFM 共享 UDS / ISO-TP，实现及服务不重复；本产品的独立 DID 配置见 `app_diag.c`。固件仅响应 CAN0 上的应用身份读取，不绑定负载、DBC 周期控制、DFlash 或其他产品任务。正常身份：`22 F1 89` → `62 F1 89 A0 01 00 00`。

[Boot 和 APP 的地址、通信及验收说明](../bootloader/README.md)。先构建 Boot 的两个目标和本 APP，再运行 [产物检查及打包脚本](../bootloader/check_targets.py) 得到有确定边界和填充规则的 `app.bin`。不要把 Boot、元数据或联合 HEX 当成纯 APP 交给上位机。
