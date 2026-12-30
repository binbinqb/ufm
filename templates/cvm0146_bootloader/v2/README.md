# @NAME@

CVM0146 EVB · 工程 Boot 自带 PFlash 擦写能力，限定隔离 EVB。

使用 PRJ 刷新，Keil AC6 Rebuild 后检查 obj/bootloader/verification.json。业务代码放在 src 和 board，工程配置见 project.json。生成和核验不会自动下载。

Boot 角色使用公共 UDS/ISO-TP，静态注册 10/11/22/34/36/37。src/diag/boot_diag.c 负责服务绑定及 U4 单作业，src/upgrade/boot_protocol.c 仅负责原单槽事务。78/51 真实 TX 确认前不推进介质/复位，S2 仍仅用于救援。未启用量产鉴权或外部 FlashDriver。
