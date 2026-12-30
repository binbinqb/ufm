# UFM CAN 上位机 · U8

适用于独立 CVM0146 EVB、已验 U7 Boot 29C081D4、CAN0 500 kbit/s、经典 11 位 0x7E0 → 0x7E8。不要连接实车或功率负载。APP 和 Boot 工程不需要更新。默认使用模拟模式，启动不会发送 CAN。

## 日常升级

1. 在 Keil 完整编译 APP，确认 AfterMake 校验通过。使用 [APP 编译目录](../../project/app/build/artifact/) 本次生成的 app.srec。界面会显示实际选择的文件路径、长度、CRC 和 Build ID，请避免选到旧镜像。
2. 双击 [start.cmd](start.cmd)，选择「UFM CVM0146 EVB（V1）」和「Kvaser（真实台架）」，选择板子所在的 CANlib 索引（本次台架为 0）。关闭其他占用同通道的软件，勾选独立 EVB 确认。
3. 在「下载」页只选 app.srec。可选「异步保存 CAN 日志」。点击「升级 APP」，核对弹窗里的通道、文件和 Build ID 后确认。若开启日志，选择保存目录。取消选择不会开始传输。
4. 等待「升级完成，已复核 APP 版本和 Build ID」。100% 表示收到复位响应后已重新读取到预期的 APP 和 Boot 构建身份。可在「测试」页再次查询。构建短标识和 CRC 不能替代真实镜像认证或整片读回。

单独一个 SREC 可用。真实模式会检查记录校验和、固定地址和容量、向量、入口、UFVR 角色、版本与记录 CRC。存在同目录 manifest.json 时自动核对清单绑定的 app.srec 和 app.bin，缺件或错配会停止。存在 verification.json 时核对目标、Build ID 和载荷摘要。保留完整构建目录可得到更多检查。单独的 SREC 无法独立证明没有缺失未覆盖的数据记录，请使用本次编译的完整原件。

## 运行边界

- 每次操作重新查 ECU，不使用缓存的许可。APP 入口核对 Boot ID，再请求 10 02，等待 78 和 50 02，重新查 Boot 的 F1A0。仅在 READY 且许可有效时发送 34。36 每块至多 256 B，37 提交逻辑镜像 CRC，11 01 请求复位。收到 51 后等待 1 秒复查角色、版本及 Build ID。
- 如果已经在兼容 Boot，前提为设备报告允许编程且不在进行中的事务。Boot 仅提供角色和状态，无法在此路径擦除前核实 Boot 的 Build ID。仅用于已确认的独立 U7 设备。空板或掉电后若设备没有写入许可，软件停止；冻结固件没有远程开通接口。首次安装和中断恢复不能在该条件下完成。
- 点击停止、断线或错误均不自动重试。已发出的删除、编程和复位动作不保证撤销。复位后检查失败时先查身份并核对最后响应，不能根据上位机错误推断旧镜像仍有效。
- 真实升级走 Boot 原有写入实现。[独立 RAM Driver](flash_driver/README.md) 单独构建，当前 V1 不支持下载或执行外部驱动，界面无需选择它。
- 日志使用有界队列和异步批量写入，PC 单调记录时刻与适配器 RX 时间分列。显示缓冲丢弃不等于 CAN 丢帧。详细证据见 [U8 验收记录](U8验收.md)。

## 环境与测试

Python 3.12 x64、Kvaser CANlib。已有虚拟环境可直接启动。在本目录新建环境或运行离线测试：

~~~powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
.\.venv\Scripts\python.exe main.py --smoke
.\.venv\Scripts\python.exe -m unittest selftest release_selftest trace_selftest upgrade_selftest app_selftest
~~~

产品定义在 products.json。新增配置默认仅模拟。真实升级只为上述固定产品打开；双文件 preflight 函数仅供旧离线解析回归，GUI 不调用。
