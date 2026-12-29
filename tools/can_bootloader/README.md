# UFM CAN Boot V1 — Python 上位机

**仅用于独立 CVM0146 EVB，Classic CAN，无实车或负载。** 单 APP 区开发验证；没有 A/B、签名、安全认证、自动回滚或远程复位。CRC32 用于完整性，不是身份认证。作者 binbina。

## 安装和启动

Python 3.12 x64；固定依赖版本见 requirements.txt。建议单独环境，不改全局：

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
.\.venv\Scripts\python.exe main.py
```

Windows 已构建 .venv 时，也可以双击 start.cmd（默认离线模拟）。

真实台架还需要合法安装的 Kvaser CANlib 驱动，不随工具分发。默认模拟使用 python-can virtual，不加载真实设备。依赖文档：[Qt for Python](https://doc.qt.io/qtforpython-6/)、[python-can Kvaser](https://python-can.readthedocs.io/en/stable/interfaces/kvaser.html)、[can-isotp](https://can-isotp.readthedocs.io/)、[udsoncan](https://udsoncan.readthedocs.io/)。

## 操作

- 模拟：选择 APP HEX/BIN，查询身份、执行模拟刷写；重置模拟 ECU 可重新开始。
- 真实：仅独立台架，选择 Kvaser 零起始索引和波特率（项目 CAN0 默认 500 kbps），确认独占，读取 ECU 状态。APP 身份只读。如果 Boot 构建禁写、维护门未开或状态不符，刷写按钮禁用。选择文件、换通道、波特率或模式均使旧许可失效。
- 选取正确 APP 文件，重新查询后点击刷写，确认旧 APP 可擦除、电源稳定且已备份。发送擦除请求前再次查询角色、版本、许可、状态。普通默认 Boot 构建不允许实际升级。
- HEX 校验逐条长度、校验和、地址、重叠、EOF、向量和入口；BIN 固定从 0x10000 加载，检查 MSP=0x2000F000、Thumb、Reset_Handler 位于 APP 实际数据区且 ≥0x10400。补齐 FF 至 8 字节，CRC 覆盖补齐后的字节。绝不选择合并镜像或 Boot。
- 收到 ECU 的最终 77 后才显示提交成功。松开维护键，人工复位，查询确认 APP 身份。没有 0x11 复位请求。
- 失败/取消/超时不自动重发、不续传、不自动切电；保持供电，重新查询并按台架维护流程处置。已接受的擦写作业仍可能完成，已经交给控制器的帧不能保证物理撤销。

## 协议及职责

| 阶段 | V1 |
| --- | --- |
| 身份及许可 | 22 F189；Boot 22 F1A0：许可、APP 有效确认、事务状态 |
| 编程会话 | 10 02，必须有目标物理维护许可和构建许可 |
| 启动 | 34 00 44 + 大端地址/长度；78 等待后 74 20 01 02 |
| 写入 | 36 seq + 8–256 字节数据，8 对齐，从 1 递增含 FF→00，确认 76 seq |
| 提交 | 37 + 大端 CRC32 IEEE；78 等待后 77 |

APP 区 [0x10000, 0xEF800)，不写 Boot/元数据。物理 CAN 标准帧 0x7E0/0x7E8，8 字节零填充；can-isotp 完成分帧、FC/BS/STmin、SN 与协议超时。udsoncan 生成/解释 UDS、等待匹配 0x78 终态；适配只定义本项目的严格应答长度、命令顺序与私有 CRC 参数，初始 P2 Host 2s/P2* 5.5s，UDS 总等待 120s，ISO-TP 发送有独立有界时间。一个连接同一时刻只执行一个请求，失败后不可重用；无自动重试。

- firmware_image.py：离线镜像、向量、CRC。
- boot_protocol.py：python-can 帧 I/O 适配、库 ISO-TP 和 UDS 客户端。
- simulation.py：独立虚拟 ECU 模型，不是 MCU Flash 实证。
- main.py：PySide6 界面，Qt Worker 独占会话，退出等待 worker 返回。
- selftest.py：离线单元和虚拟 CAN 正反例。

真实发送采用 python-can Kvaser 的有界 send(timeout)；错误或关闭时清理队列。Kvaser 后端不暴露所有原始硬件溢出标志，现场对硬件错误的诊断、底层驱动取消及真实时序仍需独立台架验收，不能将模拟通过视为实板通过。

## 离线验证

```powershell
.\.venv\Scripts\python.exe selftest.py
.\.venv\Scripts\python.exe selftest.py --image <APP_HEX_OR_BIN>
$env:QT_QPA_PLATFORM='offscreen'
.\.venv\Scripts\python.exe main.py --smoke
```

源码、依赖声明、文档可进 Git；不提交本机 venv、生成物、日志或外部 DLL。
