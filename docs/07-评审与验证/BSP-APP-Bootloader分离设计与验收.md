# APP / Bootloader 板级分离设计与验收

2026-12-30 · binbina · 正式工作区迁移验收（未上板）

## 1. 目标与边界

以正式 APP、Bootloader 作为当前产品基线，两工程各自维护手写板级实现，仍复用真实 CVM0146 SDK、UFM GPIO/CAN Driver、CanTrcv、ISO-TP、UDS 与公共 Boot 布局。旧 src/boards/cvm0146_evb、其余产品、SDK/reg、公共驱动/协议不修改。Standalone v3 维持原方案、paired v2/v3 保留刷新兼容；新 APP/Bootloader 默认 v4，两角色的 root/project.json 显式登记 board/ 源，生成器只负责选源、Keil XML、配置、生成清单，不覆盖 C/H。

## 2. 角色文件与调用路径

~~~text
project/app/                              project/bootloader/
 app/main.c                               bootloader/main.c
    -> board/board_bsp.c                      -> board/board_bsp.c
       Mcu_Init, Cache/预取恢复                 Mcu_Init, handoff, S2
       media check, time, WDG                  关闭 Cache/预取, media check
       board/board_can.c                       跳转判定仍由 main 决策
    -> app/diag/app_diag.c                     -> board/board_can.c
       22/10 共享UDS服务                         time, WDG 后打开CAN0
                                              -> bootloader/diag/boot_diag.c
                                                 共享UDS 10/11/22/34/36/37
 board/board_cfg.c                        board/board_cfg.c
    9 GPIO 描述符 + CAN0/TJA1042             9 GPIO 描述符 + CAN0/TJA1042
 board/boot_version_target.c               board/boot_target.c
    同一本角色 board_media_ready()            同一本角色 board_media_ready()
~~~

原21KB多产品板文件只保留真实启用的 GPIO/CAN0 配置，不带入未编译ADC、多通道CAN、managed和历史探针。所有现有9描述符均保留，LED_R/G/B，S2/S3/S4、CAN0 RX/TX/STB，未增加 GPIO 写操作。APP/Boot 各有一份具体 board_can，故意不增加共用虚表或设备管理器。APP 过去唯一使用的 evb_diag helpers 收进 app_diag.c 私有函数，原Host legacy read-only fixture仍可用旧 evb_diag 作为对照，不链接生产目标。

CAN0启动保持原顺序：配置TJA1042 standby →核对STB →RX/TX AF →500k CAN_CFG_DEF init →status →核对standby pad →normal →核对pad；失败init(NULL)撤销驱动软件所有权，再请求standby并核对pad。原 filter 在 normal 后安装，本次不改变。物理0x7E0/0x7E8、RX258/TX8、BS1、padding、8帧预算、MB16/50ms物理确认、断档 flush 和 epoch 状态保持；APP mailbox busy允许未接受的响应重试，Boot busy仍ERROR。原Flash非清状态读取分别放入 board_bsp.c，启动/Boot实际介质命令准入/APP版本读取共用本角色事实源，不改变 ECC/256B写粒度、状态命令、S2或Cache时序。

## 3. 配置与产物合同

v4新角色复用v3物理目录及 artifact 命名；旧角色v2/v3选源仍从旧目录获取。v4私有 board_cfg、board_can、board_bsp C/H 由AC6依赖证据核对，配对schema2记录各自SHA而不要求角色私有代码相同；共享 ISO-TP、handoff、布局、版本、UDS core/10/22、CAN地址和波特率保持比对。旧schema1配对兼容；真实schema1+2两个方向均已拒绝。真实PC verify_app_manifest 接受新APP交付产物。不新增外部 Flash Driver。

## 4. 隔离候选验证

| 项目 | 结果 |
|---|---|
| 现有Boot/APP Host | 33/33 PASS，包括U6差分、APP handoff、版本及产物验证 |
| PRJ Host | 26个用例全部通过；一次Windows临时目录rename WinError5，原25项和新case成功，失败项 test_roles_and_relocation 单独重试通过，未改其测试逻辑 |
| 实际Keil/AC6 APP 与Boot | 0 Error / 0 Warning，实际AfterBuild通过 |
| APP BIN | 40800 B（原40952，-152B），ED289E7C / CRC72a7dded |
| Boot BIN | 46392 B（原46440，-48B），21B3C4C3 / CRC33bc8c00 |
| RAM | APP ZI4856（原4896，-40B）；Boot同样裁减40B，但写执行RAM闭包仍1608B/76限界分支 |
| GPIO | 两镜像旧/新9×20B，顺序和名称完全相同；记录指针因链接位置变更而重定位，解析后名称/引脚字符串、其它12B字段逐字节一致 |
| Keil源列表 | APP 64单元（原65，去掉单独evb_diag）；Boot 70单元不变；零旧EVB编译源，零旧EVB依赖，重复refresh零变化 |
| 双镜像 | schema2 pair PASS，500k 7E0/7E8；旧新混配双向拒绝，真实PC预检PASS |

SHA256：APP 25ab88dda659f148279c0474719fa7aede52134d61cbac2a52ef8e614e8150a6；Boot e041b8a05d42489dca7fd8895e080e805c5c68a6321afdf9109a7fcafadd1eba。

真实候选日志见隔离目录 app-build.log、bootloader-build.log、boot-host.log、prj-host-final.log、prj-relocation-retry.log；两角色 verification.json 保留。由于编译对象/代码组织有变化，不宣称与旧v3镜像二进制相同。未进行硬件升级/故障注入，不把Host与目标编译当实板验证。

## 5. 变更清单

bsp-split-file-manifest.json 共69项（40新增、29替换），SHA256 a23ce7079363e06462209ed77274f986392f572f624725b58c580847eed4d30d；记录每个实际相对路径、前像/候选SHA和操作，不纳入构建产物、用户Keil私人设置、其它产品或 SDK/reg。合入前须再次核对正式工作区前像，无冲突才精确合入。

新增自定义 BspPilotBoot v4 真实Rebuild 0E/0W，46392 B，ID 7C09671B，SHA256 7cd0c6cbe3f203243c845db155f67c8bc5f721d0e3b7e1d4da8888f95a49a4a6；与独立APP离线配对通过；测试工程不进入69项交付清单。


## 6. 正式合入结果

经两组独立评审通过后，仅合入69项，前像/候选哈希检查无差异。原文件与两完整v3 build输出独立备份，不清除历史验证证据；未改变用户个人Keil设置。两角色正式普通Rebuild各一次，均0E/0W，AfterBuild门禁通过。

| 角色 | 构建ID | BIN B | CRC32 | SHA256 | AC6依赖文件数 |
|---|---|---:|---|---|---:|
| app | 828865CE | 40800 | 72a7dded | baa7d54697324ef70f498dc28c4bcc8538aa11ca118e626e217c2a7a229b3ef4 | 64 |
| bootloader | F9B31ECF | 46392 | 33bc8c00 | 6857cd51a19afe8d081e4f5a813d1fbd3696e131e3adae396152c491b1aa0dac | 70 |

两角色重新计算 source_identity 与报告一致；实际.d依赖无旧 src/boards/cvm0146_evb 路径。正式与隔离最终候选仅版本保留区字节变化，其余相同，零刷新差异。正式schema2配对通过；旧新schema1/2两个方向均拒绝，实际旧PC预检接受正式APP产物。证据见独立迁移目录 live-app/bootloader-build.log 及对应 verification.json，原v3构建在备份中保留。正式新生成物在 project/app/build/artifact 与 project/bootloader/build/artifact。

未操作硬件；本轮没有实际CAN台架/升级或GPIO电平测试，不把构建等价视作实板已经验收。未进行Git提交/推送。


## 7. 正式 v4 独立 EVB 实板回归（2026-12-30）

本次在第 6 节离线验收后，按用户批准范围进行一次正式镜像 CAN 升级。使用独立 CVM0146 EVB 通道 CAN0，500 kbit/s，物理请求/应答 0x7E0/0x7E8。预检确认原有 U6 镜像身份与已提交有效区读回一致、介质状态正常。仅通过 J-Link 安装已核验的正式 Boot HEX（Bank0 单范围影响 47,104 B），再次确认新 Boot、旧 APP 和提交元数据；随后由旧 U6 APP 的 10 02 发起正常 CAN 升级，经 v4 Boot 完成 34/36/37、11 01 复位，启动 v4 APP。未重试。

| 项目 | 实际证据 |
|---|---|
| 实板完整 CAN 升级 | **1/1 PASS**，U6 Boot 88C97911 / APP CF832B57 → v4 Boot F9B31ECF / APP 828865CE |
| 传输规模 | 11,985 帧、160 数据块、5,739 对 FC/CF |
| 10 02 → 51 01 | 18.2740169 s |
| FC → CF 延迟 | 最小 1.6664 ms、最大 4.5881 ms |
| 78 → 50 02 | 43.8863 ms |
| Boot 有效区读回 | 46,392 B；SHA256 6857cd51a19afe8d081e4f5a813d1fbd3696e131e3adae396152c491b1aa0dac |
| APP 有效区读回 | 40,800 B；SHA256 baa7d54697324ef70f498dc28c4bcc8538aa11ca118e626e217c2a7a229b3ef4 |
| 16 B 提交元数据 | 609f0000eddda77255464d31aab9b2ce（长度 40,800 B、CRC32 72a7dded、有效标识） |
| 正常 APP 模式寄存器 | 预检、安装后、最终有界读前/读后均 CACHE=0x000001C5、SIM_FLASH=0x00000201、FSTAT=0x00101280；未观测新增 ECC 异常 |

板子保留正式 v4 Boot/APP 运行状态，J-Link 与 CAN 工具资源已释放。原始有界读回、J-Link 日志、CAN trace 及统计保留在本地隔离实板证据目录，不纳入 Git。

**证据边界：** 这是已知 U6 APP 主动发起的一次正常升级闭环；证明 v4 Boot 实际完成升级且 v4 APP 成功启动、身份可读，不证明由 v4 APP 主动发起的升级、任意故障恢复、长时间压力、所有 GPIO 电平或真实负载经过验收。未读未编程区、未操作 DFlash/EEPROM、未整片擦除、未按 S2、未手工清 ECC；SDK/reg/业务源码未修改。
