# TIME04 非正延时与回绕

2026-12-26，基线 4b83c3f。启动或回绕后 tick 为 0，旧 time_get(0) 返回 1。修复前冻结 tick，mdelay(0) 超过 5 秒未返回。打开和关闭软件定时器时，sys_mdelay 的非正延时都会调用截止值计算。两个入口现在先判断参数，正延时路径不变。没有修改 SysTick、BASEPRI 或定时器数据结构。

- `python -B -m unittest scripts.tests.test_systick_startup scripts.tests.test_sys_runtime` 通过 5 项。原生及模拟无符号 32 位 time_t 覆盖冻结零 tick、负延时、从 UINT32_MAX 到 0 再到 1 的保留值规则及过期差值。前台模拟每轮推进 1 ms，跨回绕等 3 ms 恰好执行 3 轮。模拟 BASEPRI 从 0、0x20、0x40、0x80 嵌套进入和恢复。
- `python -B scripts/tests/time02/compare.py` 当前和数组候选通过。同期回调顺序不同，未切换实现。`python -B project/turn_lamp/tests/run_host_tests.py` 两项通过。
- 五预置独立临时目录生成工程，Keil AC6 全量重建均为 0 错误、0 警告。对照上一轮相同流程，cvm0146 的 Code 从 225380 增至 225388 B。TurnLamp、Body Demo、Managed、Cold Probe 的 Code 分别为 89532、121916、129000、147652 B，均未变。五套 RO、RW、ZI 均未变。临时 Git 版本戳仅供编译，不用于发布。
- 未烧录。主机寄存器模拟无法验证真实中断抢占。现有 Shell 测试覆盖打印时定时器增删，尚未验证嵌套命令覆盖同一快照。正延时仍要求 tick 推进，半周期以外的比较不在此次验收范围。
