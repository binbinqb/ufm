# UFM CAN 上位机

适用于独立 CVM0146 EVB、CAN0 500 kbit/s、经典 11 位 0x7E0 → 0x7E8。不要连接实车或功率负载。已验 U7 Boot `29C081D4` 保留原 V1 通路。V2 只在设备匹配已批准的配套时启用。默认模拟，启动不会发送 CAN。

## 日常升级

1. 在 Keil 完整编译 APP，确认 AfterMake 校验通过。使用 [APP 编译目录](../../project/app/build/artifact/) 本次生成的 app.srec。界面会显示实际选择的文件路径、长度、CRC 和 Build ID，请避免选到旧镜像。
2. 双击 [start.cmd](start.cmd)，选择「UFM CVM0146 EVB」和「Kvaser（真实台架）」，选择板子所在的 CANlib 索引（本次台架为 0）。关闭其他占用同通道的软件，勾选独立 EVB 确认。
3. 在「下载」页只选 app.srec。可选「异步保存 CAN 日志」。点击「升级 APP」，核对弹窗里的通道、文件和 Build ID 后确认。若开启日志，选择保存目录。取消选择不会开始传输。
4. 等待「升级完成，已复核 APP 版本和 Build ID」。100% 表示收到复位响应后已重新读取到预期的 APP 和 Boot 构建身份。可在「测试」页再次查询。构建短标识和 CRC 不能替代真实镜像认证或整片读回。

单独一个 SREC 可用。真实模式会检查记录校验和、固定地址和容量、向量、入口、UFVR 角色、版本与记录 CRC。存在同目录 manifest.json 时自动核对清单绑定的 app.srec 和 app.bin，缺件或错配会停止。存在 verification.json 时核对目标、Build ID 和载荷摘要。保留完整构建目录可得到更多检查。单独的 SREC 无法独立证明没有缺失未覆盖的数据记录，请使用本次编译的完整原件。

## 运行边界

- 每次操作重新查 ECU，不使用缓存的许可。APP 入口核对 Boot ID，再请求 10 02，等待 78 和 50 02，重新查 Boot 的 F1A0。仅在 READY 且许可有效时发送 34。36 每块至多 256 B，37 提交逻辑镜像 CRC，11 01 请求复位。收到 51 后等待 1 秒复查角色、版本及 Build ID。
- 若设备已经在 Boot，除编程许可及事务状态外，必须在擦除前核实 Boot Build ID。冻结版 V1 Boot 不提供 F1B2 时，上位机拒绝直接升级，即使其报告允许编程；可从已验证 APP 进入 V1，或由授权台架维护安装已验证 V2 Boot。空板或掉电后未获得许可、身份未知或 Driver 未匹配均停止，不发送擦除请求。
- 点击停止、断线或错误均不自动重试。已发出的删除、编程和复位动作不保证撤销。复位后检查失败时先查身份并核对最后响应，不能根据上位机错误推断旧镜像仍有效。
- V1 仍走 Boot 内部写入，不能下载独立 Driver。V2 在取得 Boot 编程许可后自动匹配并下载 [RAM Driver](flash_driver/README.md)，完整校验通过才请求 APP 擦除，不增加界面文件选项，不在异常时回退 V1。当前发布目录为空，V2 仅有离线验证，不能对真实 V2 Boot 执行升级。
- 日志使用有界队列和异步批量写入，PC 单调记录时刻与适配器 RX 时间分列。显示缓冲丢弃不等于 CAN 丢帧。详细证据见 [U8 验收记录](U8验收.md)。

## V2 恢复升级（待实板验收）

独立 EVB 存在已批准的 V2 配套时才显示可执行「恢复升级」。仍选择同一个 app.srec，并另行确认恢复；普通升级失败不会自动转入恢复。恢复只主动请求一次物理 10 02（总超时 2 s）；先确认 V2 处于 READY 并获得写入许可，再核对 Boot Build ID、F1A1 和配套，才进入常规 Driver → APP 流程。拒绝、未响应或未知身份均停止，不重试擦写。若一次请求错过启动窗口而无响应，先检查控制器供电/启动状态，再由用户明确重新发起恢复；不宣称可自动捕获反复复位中的 APP。实际启动窗口捕获及首次安装的台架验证尚待完成。

## V2 配套发布约定

受信配套仅从工具内固定的 `profiles/cvm0146-evb/` 读入，不从 APP 所在目录寻找 Driver。`catalog.json` 的 `entries` 用 `boot_build_id`（八位小写十六进制）绑定 `driver_sha256`（64 位小写十六进制）。每个完整 SHA256 对应同名目录下的 `driver.json`、`driver.bin`、`driver.srec`；只接受正式评审放行的清单（`execution_authorized: true`），独立实验构建默认不放行。

上位机在 APP 交接前核对配套，进入 Boot 后复核协议版本、F1A0 许可/READY、F1B2 构建标识和 F1A1 ABI/摘要前缀。F1A1 仅用于匹配，不是认证。目标 Boot 仍对完整 RAM 镜像做可信校验。Driver 未匹配、配置冲突、装载失败或许可关闭均不得开始 APP 擦除。

## 环境与测试

Python 3.12 x64、Kvaser CANlib。已有虚拟环境可直接启动。在本目录新建环境或运行离线测试：

~~~powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
.\.venv\Scripts\python.exe main.py --smoke
.\.venv\Scripts\python.exe -m unittest selftest release_selftest trace_selftest upgrade_selftest app_selftest fd4_selftest
~~~

产品定义在 products.json。新增配置默认仅模拟。真实升级只为上述固定产品打开；双文件 preflight 函数仅供旧离线解析回归，GUI 不调用。
