# CVM0146 单槽 APP 示例

`app.uvprojx` 用 Arm Compiler 6 将 APP 独立链接到 `0x10000`。它由相匹配的 Boot 跳转启动，不从地址零独立上电。协议走 UFM 共享 UDS / ISO-TP，实现及服务不重复；本产品的独立 DID 配置见 `app/diag/app_diag.c`。固件响应 CAN0 身份读取。配套工程 Boot 允许物理 10 02，APP 确认 7F 10 78 发完后软件复位，由 Boot 回复 50 02。APP 不擦写 Flash，不绑定负载、DBC 周期控制、DFlash 或其他产品任务。正常身份：`22 F1 89` → `62 F1 89 A0 01 00 00`。

[Boot / APP 的共同分区与通信约定](../bootloader/README.md)。APP 使用 PRJ v3 的单目标 app，手写代码在 app/main.c、app/diag/、board/；共用版本记录和板级诊断在 src/mid/boot、src/boards/cvm0146_evb/diag。APP 不引用 Boot 工程下的源文件。

Keil Rebuild 自动执行 PRJ BeforeMake/AfterMake，在 build/artifact/ 得到 app.srec、app.bin、manifest.json。旧 HEX 不代表本次通过的升级产物。每边独立构建，使用 tools/prj/build/check_pair.py 离线核对双方。

PRJ v3 工程：板级入口 board/board_bsp.c/h，业务目录 app/，SCT 位于 link/，原始构建输出 build/obj/，后处理及验证报告 build/artifact/。

板级 GPIO/CAN0 配置与诊断传输均归本工程 board/ 手写维护；PRJ v4 刷新不会覆盖。
