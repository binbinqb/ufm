# @NAME@

CVM0146 EVB · APP 继承 Boot 时钟，不能独立冷启动。

使用 PRJ 刷新，Keil AC6 Rebuild 后检查 build/artifact/verification.json。业务代码放在 src 和 board，工程配置见 project.json。生成和核验不会自动下载。

PRJ v3 工程：板级入口 board/board_bsp.c/h，业务目录 app/，SCT 位于 link/，原始构建输出 build/obj/，后处理及验证报告 build/artifact/。

Board configuration and CAN0 transport are product-owned under board/.
