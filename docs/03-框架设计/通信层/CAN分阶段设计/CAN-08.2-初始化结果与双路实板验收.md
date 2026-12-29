# CAN-08.2　初始化结果与双路实板验收

[阶段索引](README.md) · 四路独立实现均已切换到 int 返回值。板上验证范围是普通 Body Demo 的 CAN0、CAN1，500 kbit/s。板上保留本次镜像。

## 1　调用方如何判断

[公共接口](../../../../src/include/ulp/can.h) 的 init 先禁用本口 IRQ，撤销旧回调、计数和就绪资格，再检查输入。调用者必须重新编译。只有返回 CAN_INIT_OK 才继续读 status。板级仍在控制器检查通过后才请求收发器 NORMAL。

| 返回值 | 含义 |
|---|---|
| CAN_INIT_OK，0 | 配置函数已返回，UFM 冻结、设置 EACEN 和退出冻结完成。尚未证明总线有 ACK |
| CAN_INIT_INVALID，-1 | 空指针或波特率超出 1000～1000000 bit/s。init(NULL) 保留原软件清理语义 |
| CAN_INIT_CLOCK，-2 | APB 查询失败或频率为零 |
| CAN_INIT_NO_RAM，-3 | 控制器报告的 RAM 块数为零 |
| CAN_INIT_TIMING，-4 | 输入越出当前 SDK 搜索范围，或计算出的分频、段长、SJW 无法按当前约束写入 |
| CAN_INIT_FREEZE，-5 | 配置后进入冻结失败 |
| CAN_INIT_UNFREEZE，-6 | 配置后退出冻结失败 |

普通板级将初始化失败映射为 EVB_CAN_CONTROLLER_ERROR，清理后请求待机。冷启动探针单独记录 controller_init 阶段。Shell 和 JCan 在初始化失败时退出。未更改邮箱表、旧命令波特率单位、Bus-Off 策略或原厂文件。

**限制**　时序检查依据当前 SDK 搜索范围和 CBT 字段宽度。未新增产品波特率误差容限，未验证任意波特率的实际采样点。SDK 内部若不返回，外层错误码不能捕获。冻结失败也不能证明硬件已停机。

## 2　缩短后续验证周期

- 普通改动优先跑受影响的主机反例，随后用一套隔离 Body Demo 镜像验证双路实际收发。无关产品不逐批重复全量构建。
- 时钟返回失败、错误段长、冻结失败、失败重初始化及回调清理保留主机注入。CAN2/3 没有外接台架，保留四路主机检查。
- 修改公共签名、生成器或发布前，再按影响范围扩大构建和回归。涉及硬件过滤时增加命中与拒绝对照，不能用业务帧正常收发代替。

## 3　实际结果

| 检查 | 证据 |
|---|---|
| 主机 | 驱动与 Shell、Bus-Off、系统运行时、板级与冷探针、TurnLamp 合计 7 项通过。CAN 专项 7 项通过 |
| ArmClang | 四路驱动、普通和冷探针板级、Shell 与 JCan 单文件通过。历史 JCan 的 printf(usage) 有一条格式警告 |
| Keil AC6 | 隔离 evb_body_demo.config 全量重建 0 错误、0 警告。Code 123532、RO 3396、RW 1088、ZI 10536 字节 |
| 烧录 | 两次 1 MiB PFlash 备份与交接后复读一致。Bank 0 前 129024 字节，HEX 覆盖 127052 字节，其余 1972 字节沿用原值。全片读回逐字节匹配。未操作 DFlash 或 EEE |
| 双网 | Kvaser 物理 CH1 → CAN0、CH2 → CAN1。首次窗口含烧录前旧帧，仅用重新开通并排空后的独立窗口统计。183 帧，未观察到错误帧、扩展帧或越口 ID |

独立采集先观察 1.6 秒。CAN0 的 0x180、0x182 周期中位数分别为 50.08、100.14 ms。CAN1 的 0x280、0x281、0x282 分别为 100.14、100.10、500.58 ms。

随后约每 50 ms 发一次 CAN0 的 0x120（00 58 F4 01 FA 00）和 CAN1 的 0x221（00 00 00 00 F4 01 FA 00），持续 0.75 秒，未发送远端授权。0x180 和 0x280 的 CommandQuality 均变为 FRESH，CAN0 回显标签 0x58。停发观察 1.2 秒，两路均变为 STALE。此结果只证明命令接收、状态回传及超时转换，未验证输出动作、精确超时边界、物理故障或满载。

测试结束已关闭测试进程的 Kvaser 句柄，继续观察总线时需在线节点提供 ACK。COM5 是 CH343，本次不依赖串口。未恢复旧镜像。

## 附录　复核依据

隔离构建使用 99143c3 加本批 CAN 固件文件。未合入并行存储改动。本地记录目录为 outputs/can082-nm7j8sqy，包含 build.log、before.bin、check.bin、after.bin、load.log 和 clean.json。备份仅在本机保存。

- 旧 PFlash SHA-256 为 `cd5759f4693894c53517a2e8f3a24e6a69dddfa69f8864694386575b06c1fde5`。
- 新 PFlash SHA-256 为 `dd3e12fd00b00bdcd0d8e0cab3958753b26b669d6a9ae09c4ea5c70756dd6d29`。

主机复测从仓库根目录执行。

~~~powershell
python -B -m unittest scripts.tests.test_can_cvm0146_startup scripts.tests.test_sys_runtime scripts.tests.test_evb_managed_board scripts.tests.test_turn_lamp_comm_init -v
Set-Location tools/can_dbc_tools
python -B -m unittest discover -s tests -p 'test_can*.py' -v
~~~
