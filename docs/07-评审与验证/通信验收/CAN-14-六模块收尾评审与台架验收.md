# CAN-14 六模块收尾评审与台架验收

2026-12-29，工作树基点 206daa9，包含此前 CAN 阶段改动。此次为源码自评和隔离台架验证。依据 [通信权限与配置所有权](../../03-框架设计/通信层/CAN分阶段设计/CAN-14-通信权限与配置所有权.md)、[编码规范 V0.5](../../04-工程规范/coding.md)、[公共头文件设计取舍](../../04-工程规范/公共头文件设计取舍.md) 和 [文档规范](../../04-工程规范/docs.md)。

## 1. 逐模块结论

| 模块和源码位置 | 偏差或风险 | 处置和依据 |
|---|---|---|
| CAN Driver，can0_cvm0146.c、can1_cvm0146.c 的 handle_ioctl | 初始化检查与寄存器操作写在同一短路条件中，不便逐步确认错误出口 | 拆开检查，保留冻结应答、邮箱复核、恢复等待次数和四路独立实现。板上确认 CAN0 停机重开 |
| CanTrcv，can_trcv_tja1042.c 的 tja1042_set、check_stb | 写入和读回分别定义电平，后续修改容易不一致 | 共用 stb_level，仍分开处理不支持、读失败和失配。主机覆盖异常电平 |
| CanIf，canif.c 的 canif_managed_limit_tx | 仅为清队列而再次发布 FULL，限制状态未传到业务查询 | 提取 discard_managed_tx，限制不变时保留已入队协议帧。protocol-only 用例核对发送结果和队列深度 |
| CanNm，can_nm.c 的 can_nm_init、产品 comm_init | 复制静态配置占用每路 RAM，两个构建分支重复初始化 | 改借用只读配置，统一在绑定前初始化。主机核对指针、无效输入和时间回绕 |
| CanSM，can_sm.c 的 observe、can_sm_get | 原先只检查两个有效标志，轮次号不同仍可能开放业务 | 同一轮次判定用于查询与推进。epoch-mismatch 用例先检查查询阻断，再检查本路关闭及另一通道维持 |
| ComM，com_m.c 的 com_m_get_access | 有本地请求时，仅协议限制尚未解除也可能报告 FULL | 读取 CanIf 限制快照，等限制解除才报告 FULL。修复前两个新增场景在两种枚举宽度下均复现，修复后通过 |

回归还发现生成文件引用同目录残留的 ulp/config.h，使模拟板测试意外启用 ADC。stack.py 改为按编译包含路径查找，测试显式提供隔离配置。未修改现用产品配置、原厂 SDK 或正式 build 目录。

## 2. 主机证据

本机证据目录为 outputs/can14-82eee7e4。red.log 为修正前两项断言失败。final-normal、final-managed、final-cold-probe、final-lifecycle 四份日志分别记录 52、46、30、8 次通过，覆盖 native 和 short-enum。以下命令在仓库根目录运行。

```powershell
python -B project/evb_body_demo/tests/run_host.py
python -B project/evb_body_demo/tests/run_host.py --managed
python -B project/evb_body_demo/tests/run_host.py --cold-probe
python -B project/evb_body_demo/tests/run_host.py --lifecycle
python -B -m unittest scripts.tests.test_can_nm scripts.tests.test_can_trcv scripts.tests.test_can_cvm0146_startup scripts.tests.test_evb_managed_board scripts.tests.test_sys_runtime
python -B tools/can_dbc_tools check project/evb_body_demo/config/evb_body_demo.json
```

unit3.log 记录 8 项通过。工具硬件导出 7 项和通信栈配置 3 项通过，生成一致性通过。受管主机模拟环境下 can.h、can_trcv_tja1042.h、canif.h、canif_managed.h、can_nm.h、can_sm.h、com_m.h 分别单独包含并通过 GCC 语法检查。

## 3. 目标构建

Keil AC6 隔离全量构建，Body Demo 使用 CAN_MANAGED 和 EVB_BODY_DEMO_NM_PROBE，0 错误、0 警告。单位为字节。

| 版本 | Code | RO-data | RW-data | ZI-data | 单路 CanNm 实例 |
|---|---:|---:|---:|---:|---:|
| CAN-13 默认台架矩阵 | 136560 | 3564 | 1184 | 10084 | 60 |
| CAN-14 同配置 | 136752 | 3564 | 1184 | 10060 | 36 |

以 outputs/can13-44fbbccd/build.log 和本次 final.log 对照。静态 RAM 减少 24，代码段增加 192。未测量栈峰值。保留轮次、业务权限和错误路径检查。

## 4. 板上证据

2026-12-29 09:07 左右，CVM0146 EVB 隔离台架，Kvaser CH1/CH2 接 CAN0/1，均为 500 kbit/s。J-Link 双备份比对后只烧录一次，1 MiB PFlash 回读与预期逐字节一致。保留探针固件，复位后会自动请求通信，9 秒后持续发报。回读 SHA-256 为 5104e1f9cbcf65ec6c841b8d534ac5d8d9939acc3e5a91474b2bc282c130bd89。

| 输入 | 判据 | 实际结果 | 本机证据 |
|---|---|---|---|
| CAN0 释放后注入 0x511 重复请求 | 允许 NM，阻断业务 | 650 ms 内仅 4 帧 0x510，数据均为 10 00 00 00 00 00 00 00 | traffic.json 的 nm_hold |
| 保持静默 | 冻结且无 CAN0 发送 | 1.65 秒观察窗无帧，约 7.5 秒 MCR 0x59A30060，STOPPED，轮次 1 | load.log、traffic.json |
| 9 秒本地重新请求 | 退出冻结，新轮次恢复业务 | 约 12.5 秒 MCR 0x00A30060，AVAILABLE，轮次 2，双路 OFF 输入和超时检查通过 | board.log、load.log |
| CAN1 持续业务 | 无同步停机 | 两次均为轮次 1，0x280 共 122 帧，最大间隔 100.35 ms | traffic.json、load.log |

两路共采集 556 帧，0 错误帧。相较 CAN-12，停机与重开结果一致。本次未在实板强制造成轮次失配，也未测远程唤醒、整机休眠电流、真实 Bus-Off、CAN2/3 外总线或长期反复启停。结论限于本次隔离台架。

## 附录　参考依据

- [AUTOSAR CanIf](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANInterface.pdf) 和 [CanSM](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANStateManager.pdf)。classic-platform 的 communication/CanSM/src/CanSM.c 调用 CanIf_SetPduMode。AutoAS 的 infras/communication/CanSM/CanSM.c 区分 STOPPED、SLEEP、STARTED。UFM 分开核对权限和硬件停机。
- [ComM](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_COMManager.pdf) 和 [CanNm](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANNetworkManagement.pdf)。AutoAS 的 ComM/ComM.c 调用 Nm_NetworkRelease，classic-platform 的 CanNm/src/CanNm.c 区分 READY 到 NORMAL 与 REPEAT 的转换。保留独立用户请求与网络保持。
- [CAN Driver](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANDriver.pdf) 和 [CanTrcv](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_CANTransceiverDriver.pdf)。对照 classic-platform 的 drivers/CanTrcv/CanTrcv.c 中 CanTrcv_GetOpMode，保留本板 STB 引脚检查与控制器冻结检查各自的证明范围。
