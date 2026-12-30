# UFM 通用 CAN 上位机 — 升级页面第一步

**仅限独立 CVM0146 EVB，无实车或功率负载。** 当前完成产品选择、双 SREC 文件预检、APP-only 虚拟 CAN 下载和测试页基础框架。FlashDriver 的实际地址、链接契约、装载/执行授权及双产物升级协议尚未定义；不执行、不传输 Driver。真实升级入口和应用层真实下载方法均关闭，独立 EVB 当前只读身份、状态及软件版本查询已通过；真实下载未放行。不能将格式通过、APP-only 模拟或 CRC32 当作安全认证和真实刷写证据。

## 启动

Python 3.12 x64；依赖版本固定于 requirements.txt。独立环境：

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
.\.venv\Scripts\python.exe main.py
```

已有环境可以执行 start.cmd。真实只读查询还需要本机合法安装的 Kvaser CANlib 驱动。

## 产品配置

`products.json` 是产品入口。选择产品后自动显示全部参数，页面不允许手改 ID/波特率。示例：

```json
{
  "products": [
    {"product_name":"UFM CVM0146 EVB（V1）","tx_id":"0x7E0","rx_id":"0x7E8",
     "bitrate":500000,"simulation_only":false}
  ]
}
```

- product_name：唯一产品名称。
- tx_id：**上位机发送**、ECU 接收的 11 位标准 CAN ID；rx_id：**上位机接收**、ECU 发送的 ID；二者不能相同。
- bitrate：bit/s（125000/250000/500000/1000000）；虚拟 CAN 无物理位速率，仅展示配置。
- simulation_only：未验证产品必须为 true。目前真实许可仅是已验证 EVB 0x7E0/0x7E8/500 kbps 的只读契约，不代表该产品可以升级。新增虚拟产品无需改协议源码。
- 产品/模式/通道/文件变化立即撤销旧查询资格，模式与通道切换还需重新确认台架。

## 下载与测试

```mermaid
flowchart TD
    A[选择产品 JSON] --> B[自动设置主机 TX/RX、bitrate]
    B --> C{模拟或真实}
    C -->|模拟| D[独立 Driver 和 APP SREC]
    D --> E[Driver 仅记录格式检查]
    E --> F[APP 范围、向量、对齐及 CRC32]
    F --> G[虚拟 CAN V1 APP-only 下载]
    C -->|真实| H[独立 EVB 已确认]
    H --> I[仅 F189/F1A0 查询]
    H --> J[双产物升级禁用]
```

下载 Tab 选择两个不同的 SREC，预检后才会启动虚拟通讯。Driver 只检查 Motorola S-record 记录语法、长度/校验和、数据地址宽度和溢出、重叠、可选 S5/S6 计数及终止 S7/S8/S9；**未知 Driver 目标地址、独立资格和执行条件均未验**。APP 还需满足 CVM0146 演示镜像契约：地址区间 [0x10000,0xEF800)，完整向量、MSP=0x2000F000、Thumb Reset_Handler 位于实际提供的 APP 数据，首半字不是填充。终止记录声明的非零入口须处于实际 APP 数据区；MCU 使用向量入口，声明值不用于启动。空洞填 FF，补齐到 8 字节后计算 CRC32 IEEE。后端仍可读取已有 HEX/BIN，GUI 采用双 SREC。

测试 Tab 保留 F189 角色及协议版本、F1A0 升级许可，新增冻结的只读版本字段：

| DID | 内容 |
| --- | --- |
| F1B0 | Boot 软件版本：格式=1、major、minor、patch（4 字节） |
| F1B1 | APP 软件版本：同上 |
| F1B2 | Boot 构建输入 SHA256 前 4 字节（8 位十六进制文本） |
| F1B3 | APP 构建输入 SHA256 前 4 字节（8 位十六进制文本） |

F189 不是软件构建版本。NRC31 表示目标未提供对应字段，界面显示不可用，绝不借用 F189、填充版本或声称真实安装状态。其他 NRC、错误长度/格式、超时均按查询失败处理，不沿用旧结果。构建短标识用于辨认记录，非镜像哈希、签名或认证。独立 CVM0146 EVB 已实际验证 APP 运行态读取 F189、F1B0–F1B3，并在界面分别显示协议、Boot/APP 软件版本和构建短标识。ECC 相关真实回读边界及其他产品仍待验；上位机离线合约测试不等同实板，真实下载仍未放行。扩展会话、EOL 等仍禁用。

### 可选 APP 发布清单（BL03）

下载页可选择 BL01 生成的单 APP 清单（ufm-image-artifact-v1）。清单必须属于 CVM0146-evb、cvm0146-single-slot-v1、role=app、target=app，execution_authorized=false。关联文件只能是清单同目录 app.srec 与 app.bin，且选择的 APP 路径必须对应该 app.srec。工具验证原始文件 SHA256、SREC 实际归一载荷与 BIN 各字节相同、长度、归一 SHA256 和 CRC32，S7 声明与 APP Reset 向量一致。文件/清单不合格时不进入模拟下载。

source 与 inputs 的提交、源快照、版本头、HEX/MAP/AXF 摘要只是清单声明；本工具没有读这些构建输入，不声称验证来源或签发者。没有清单时保留原有 APP-only 仿真路径；有无清单均不授予真实写权限。FlashDriver 的资格及实际执行协议独立待实施，不发、不装载、不执行；不接受 Boot 制造产物清单作为 APP。

升级进度只表示本次两文件预检和 **APP-only 仿真**；100% 仅在模拟端最终提交成功。取消/超时不自动重发、续传、切电或远程复位。

通信日志在实际 python-can 收发边界打点：`[HH:mm:ss.mmm] CAN_TX / CAN_RX ID=0x... DLC=... HEX`，本机观察时间，不是控制器硬件时间戳；TX 在 send 返回后记日志，RX 在读取到帧时记日志，并丢弃本地 TX 回响。Qt 使用限长队列、定时批处理和限长可见文本，出现队列溢出明确报数量。虚拟 CAN 截图/日志不是实板证据。

## 后端职责

- product_profiles.py / products.json：校验并选择配置。
- srecord_image.py：独立 SREC 格式解析，不执行数据，不进行 Driver 合格判定。
- firmware_image.py：CVM0146 APP 预检及 CRC32。
- boot_protocol.py：python-can CAN I/O 适配、可配置 host IDs、can-isotp 与 udsoncan V1 客户端；真实会话的下载方法也拒绝。
- release_manifest.py：单 APP 清单只读完整性验证，无授权。
- simulation.py：虚拟 ECU APP-only 模型。
- main.py：Qt 下载/测试页、有限日志及 worker 生命周期。
- selftest.py / upgrade_selftest.py：V1 及本页离线回归。

V1 仅为当前 APP 模拟使用，物理 CAN 标准帧 8 字节零填充，库负责 SF/FF/CF/FC/SN 与 P2/P2*。既有 DIDs 22 F189、22 F1A0；模拟会话和下载 10 02、34 00 44 + 地址/长度、36 seq/data、37 CRC32；配套 APP 入口使用 download 的 from_app=True，收到 50 02 后重查 B0、许可和 READY，提交后发送 11 01。真实 GUI 仍只读。不新增任何 Driver 装载、执行或双产物真实协议。真实 CAN 后端没有公开所有 Kvaser 溢出标志；本次独立 EVB 只读版本查询已通过；其他产品及未覆盖硬件边界仍需独立台架验收。

## 离线验收

```powershell
.\.venv\Scripts\python.exe selftest.py
$env:QT_QPA_PLATFORM='offscreen'
.\.venv\Scripts\python.exe upgrade_selftest.py
.\.venv\Scripts\python.exe release_selftest.py
.\.venv\Scripts\python.exe main.py --smoke
```

只提交源代码、产品 JSON、依赖声明及文档；不提交本机虚拟环境、构建产物、日志、截图或厂商 DLL。

## 持久化 CAN 日志

勾选“异步保存 CAN 日志”后，开始操作时选择目录。每次会话新建一个 UTF-8 文件，首列为单调时钟纳秒数，后接本地时间、方向和 CAN 数据。接收帧有驱动时间戳时另记 rx_ts（秒），发送回调不提供硬件发送时间。接收与发送分别在软件回调点记录，不能直接当作总线硬件时间戳。显示缓冲与文件队列独立。通信线程不做磁盘 I/O，后台每 128 条或空闲 100 ms 刷新，退出时排空。队列上限 16384 条，超限或写失败会报告日志不完整，此时先核对 ECU 状态，不能据此推定 ECU 操作失败或重发。默认不保存文件，不改变真实下载限制。
