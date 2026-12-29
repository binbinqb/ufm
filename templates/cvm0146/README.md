# @NAME@

CVM0146 EVB 独立冷启动工程。使用 Keil µVision 5 和 Arm Compiler 6 打开同目录的 @NAME@.uvprojx，执行 Rebuild。需要 CVA.M01 设备包及仓库相对路径下的 UFM 和原厂 SDK。

入口位于 src/main.c。默认前台等待中断，不启动外设、看门狗服务或周期任务。新增业务文件请登记到 project.json 的 sources，再用 UFM 工程工具刷新。手写源码和板级文件由产品维护。

镜像从地址 0 开始，不能与 Bootloader 共用。生成工具只创建工程，不执行下载。
