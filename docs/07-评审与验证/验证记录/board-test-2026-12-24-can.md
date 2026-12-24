# 2026-12-24 CVM0146 CAN 驱动实板验证

**范围：** 本轮 CAN 驱动整改后的目标编译与实板冒烟；不是 CAN 驱动的完整验收。原始证据保存在本地受控归档（具体位置不公开）（不随公开提交发布）。

## 固件与现场

- 隔离工作副本从当时工作树生成；仅用于保护板上原数据，把 `CONFIG_FLASH_NVM`、`CONFIG_NVM_CMD` 关闭，其余 CAN/EVB 配置同 `configs/cvm0146.config`。
- Keil UV5：0 Error(s), 0 Warning(s)，Program Size Code=195148 RO-data=13020 RW-data=2504 ZI-data=22612。
- 测试 HEX SHA-256：`186d4a2b8f4ff4d4d0775eb06e54ea28b880694072ce3929adb7df9160dccc78`。
- 测试前整片备份 PFlash 与 DFlash，完整性摘要与备份原件仅保留于本地受控证据。
- 烧录后逐字节对照 HEX 的 208444 个数据字节，0 不一致；整个测试期间 DFlash 前后 SHA-256 相同。测试后回写原 PFlash 并整片回读，SHA-256 与原备份一致，DFlash 仍一致；原固件已重新运行。

## 结果

| 项目 | 实测 | 结论边界 |
|---|---|---|
| 启动与端口就绪 | `can_init_status[0..3]` 读到 `01 01 01 01`；`evb_health` 的 adc/can/i2c/comm 启动故障计数均为 0；comm_init=0；clock_hz=120000000 | 这次配置/板上启动成功；不能证明 SDK 无界等待问题消失 |
| 正常总线负载 | Kvaser Hybrid 两路 500 kbit/s 打开后，CAN0 收到 0x180/0x181，CAN1 收到 0x200/0x201/0x210/0x220/0x250/0x18ff0030；`can status` 稳定为 state=0，TEC 逐步回落 | 证明正常收发路径存在；未测高负载时限 |
| Shell 发送经 CanIf | `can send 125 01 02 03` 返回 `<+0, OK!`，Kvaser CAN0 收到一帧 0x125、载荷 `010203` | 队列/调度成功不等于对端已确认业务含义 |
| 寄存器视图 `can regs` | CAN0/CAN1/CAN2/CAN3 均可打印并返回提示符；CAN0/CAN1 显示 IMASK2/IFLAG2，CAN2/CAN3 按通道跳过 | 实板首次运行时发现 CAN2/CAN3 读 IMASK2/IFLAG2 会进入 HardFault（MMFAR=0x40040024），已修 `can_cmd.c` 为仅 channel<2 时读取，重新烧录后四个通道再次验证通过 |
| CAN0 Bus-Off 注入 | `GPIO CAN0_STB=1` 4 s 后：state=2、TEC=9、events=0x0746；恢复 `CAN0_STB=0` 2 s 后：state=0、TEC=0、events 仍保留；随后发送 0x124 成功并被 Kvaser 收到 | 证明了状态/事件读取和自动恢复的外部表现；未在此路径安装错误 ISR，不能验证 ISR 单次采样与双向量去重 |
| 人工不可注入的改动 | `can_filter` 冻结/解冻失败降级、`can_flush_tx` 的 ABORT→TX_INACTIVE 回收、RTR 拒绝分支 | 只有 Host 用例证据；当前板上 Shell 没有触发这些路径的命令，未冒充实板通过 |

## 说明

- 测试期间发现并修复了一个旁路问题：`can regs` 原本无条件读 IMASK2/IFLAG2；CVM0146 的 CAN2/CAN3 仅 32 个邮箱、无这两个寄存器空间，读操作会导致 HardFault/看门狗复位。修复后 Host CAN 启动用例通过，目标重新编译后实板四通道 `can regs` 均通过。
- 测完已恢复测试前 PFlash；测试镜像（无 NVM）不是交付镜像。这次没有测试 CAN 错误中断安装路径、长稳、压力、`can_flush_tx` 或 TJA1043。
- 当前结论：CAN 驱动正常路径及基本状态/恢复路径已有本轮实板证据；完整验收仍受上一记录列出的未注入项和目标最终配置的最终构建约束。
