# FEE03h-1 V1 绑定分离验收

2026-12-27，依据 [FEE03h 评审](../../03-框架设计/存储层/FEE03h-V1与V2后端绑定和构建选择评审.md)。

## 改动和边界

nvm_cvm0146.c 保留公共块表、CRC8、队列、命令及前台入口。nvm_fee_v1.c 接管页 64、65 的 Flash 操作、扇区、缓存、GC 和状态转换。nvm_backend.h 声明两次调度入口和唯一的方法表。Makefile 仍只选 V1，尚未接入 V2。已有工程清单须在 nvm_cvm0146.c 同组加入 nvm_fee_v1.c。

启动仍按后端初始化、Nvm_Configure、Nvm_ReadAll 排队执行。每轮先推进后端再推进 NVM。块号 0x10，16 字节业务数据加 CRC8，记录长度 17 字节，工作缓冲区按 8 字节对齐。Shell 保留 fee 字段，显示后端映射后的状态，原始 UNKNOW 和 ERROR 均显示为 NVM_STATUS_ERROR。入队提示只代表受理。

## 验证

- scripts/tests 下运行 python -B -m unittest test_nvm_storage test_nvm_cvm0146_checked test_nvm_v1_link test_sys_flash_startup，4 项通过，含 72 个启动组合。原故障注入测试继续观察内部介质和 RAM。新增测试以独立源文件链接，核对对象清单、Shell 与命令四种组合及公共绑定无 Fee_ 符号依赖。GCC 使用测试命令声明，未运行真实串口命令。
- 单个隔离 AC6 SRAM 镜像，Cortex-M4、短枚举、-Os、microlib。按 NVM Makefile 选取公共源文件和 V1，链接 nvm_v1_link.c 的 RAM 介质，关闭 Shell。另以 AC6 编译启用 Shell 的绑定对象，未链接到镜像。未构建完整 EVB 产品。
- J-Link SWD 在 0x20001000 加载并校验镜像。测试初始化、排队写入、前台推进、重新初始化及读回，确认重读无额外写擦。0x20000000 回读 ABC0FEED、00005631、00000000，测试返回零。复位放行原固件后，Kvaser 通道 0 观察到 0x182、0x183，窗口内未见错误帧。没有修改 PFlash、DFlash 或 EEE。重新初始化不等于物理掉电。

## 剩余工作估算

以一人连续开发、无需调整硬件或介质格式为前提。FEE03h-2 的 V2 作业复用、错误交接、读写及维护联调约 1.5～3 个工作日。FEE03h-3 的互斥配置、链接裁剪与单工程验证约 0.5～1 个工作日。两项完成后可评估软件集成。

取得 EEE 关闭且分区获准的器件和可控断电条件后，实际擦写、搬运、重启、断电恢复、时序测量及回归另估 2～4 个工作日。发现介质异常后需重新估算。等待器件、完整耐久性试验、V1 数据导入、跨版本回退和 NVM 按块冗余不在此估算内。
