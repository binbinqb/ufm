# UFM CAN Boot V1 上位机

适用范围：**独立 CVM0146 EVB**，Windows x64，Classic CAN，无实车或功率负载。此版是单 APP 区的开发验证工具，无 A/B、自动恢复、镜像签名或远程部署。CRC32 用于完整性校验，不是认证。源码作者：binbina。

## 启动和验证

在此目录使用 .NET 10 SDK（或具备 .NET 10 引用包的更新 SDK）及 .NET 10 Windows Desktop Runtime：

```powershell
dotnet build .\Desktop -c Release --configfile .\NuGet.Config
dotnet run --project .\SelfTest -c Release
.\Desktop\bin\Release\net10.0-windows\UfmBoot.Desktop.exe
```

没有外部 NuGet 包；模拟模式不需要 Kvaser。若选择真实台架，需本机已安装 Kvaser x64 CANlib 驱动（系统 `canlib32.dll`）；不随工具分发。驱动适配参考 [CANlib 原生接口](https://webhelp.kvaser.com/canlib/canlib_8h.html)和 [Kvaser 的发送、接收说明](https://webhelp.kvaser.com/canlib/page_user_guide_send_recv.htm)。本工具绑定合法安装的库，仅支持物理、独占通道。

## 界面流程

1. 默认是**模拟**。可查询仿真 ECU，或选已链接的 V1 APP 固件完成一次模拟刷写；模拟数据只保存在本进程，重置模拟 ECU 可恢复初始状态。不访问 CAN。
2. 实板验证时，确认 EVB 独立，选「Kvaser」，选正确的 **CANlib 零起始索引**和波特率（项目默认 CAN0、500 kbps）。不要根据插头上的通道名猜索引，不与其他抓包程序共用通道。勾选台架确认后，使用「读取 ECU 状态」核对 Boot 身份与升级许可。未查询到兼容 Boot 和有效许可时，刷写按钮禁用。构建禁写或未开物理维护门时只能查询。APP 身份只读；请按目标项目的维护键流程人工进入 Boot。
3. 选择该 EVB 项目的 APP HEX 或 BIN。HEX 检查校验和、范围、重叠、EOF、向量和入口实际存在，空洞填 FF；BIN 固定从 `0x00010000` 加载。报告的 CRC 覆盖填充至 8 字节对齐后的有效下载范围。请勿选择 Boot、不对应的应用或合并镜像。
4. 「擦除并刷写 APP」默认不执行，需要明确确认。确认后重新核对身份、升级许可和会话。收到最终 `77` 才宣布持久提交；此版不发诊断复位命令。松开维护键，人工复位，再查询确认 APP 身份。
5. 超时、意外响应或主动停止会关闭 CAN 会话，并停止发送新的请求。已经接受的擦写作业可能仍在 ECU 运行；**不自动续传、重发、回滚或断电复位**。保持供电，重新查询状态，按台架维护流程处理。维护门打开时「未确认有效」包含未做冷验，不代表已证实损坏。

## 协议边界

CAN：11 位标准数据帧，`0x7E0` 请求、`0x7E8` 应答，零填充到 8 字节。ISO-TP 支持 SF、FF、CF 和 FC；按 ECU 的 BS/STmin 前进，拒绝非法 SN/PCI/DLC、过长报文和异步错配；有帧超时、P2/P2*及每项请求的绝对超时。

| 步骤 | 请求及成功应答 |
| --- | --- |
| 身份与许可 | `22 F189` 得 Boot/App 角色和版本；Boot 的 `22 F1A0` 得维护门、APP 有效确认和事务状态 |
| 编程会话 | `10 02` 仅在目标接受物理维护门时进入 |
| 下载启动 | `34 00 44` + 4 字节大端地址和长度，等待 `7F 34 78` 后最终 `74 20 01 02` |
| 写入 | `36 seq payload`，每块 8–256 字节、8 字节对齐，首序号 1，含 FF→00 回卷；匹配 `76 seq` 才前进 |
| 提交 | `37 CRC32`（4 字节大端，IEEE）；等待最终 `77`，否则不报成功 |

镜像区为 `[0x00010000, 0x000EF800)`，禁止接触 Boot 或提交元数据区。Host 额外提前拒绝错误链接地址、固定 MSP 不符、未标 Thumb 的入口、入口越界或填充洞；MCU 仍独立验证。P2 Host 余量 2 秒，收到匹配的 NRC 78 后等待 5.5 秒，每项请求总等待上限 120 秒。该 V1 没有事务标识，因此一条链路只允许一个已串行执行的请求；失败后关闭连接，不盲目重用以前的应答。

## 文件职责与证据

- `Core/FirmwareImage.cs`：HEX/BIN → APP 地址与向量预检 → 8 字节补齐 → CRC。
- `Core/IsoTpClient.cs` + `BootClient.cs`：CAN 帧 → ISO-TP → V1 UDS；固件流程不依赖 GUI/厂商 DLL。
- `Core/SimulationLink.cs` + `SimulatedEcu.cs`：离线帧级演示；可注入独立 ECU 模型做对照。
- `Desktop/`：WinForms 操作与授权、Kvaser 本机适配。
- `SelfTest/`：离线正反例，覆盖序号、FC、超时、挂起应答、镜像边界、CRC 和取消。此证据**不等于** Kvaser 收发、目标擦写、掉电恢复或实板复位通过。
