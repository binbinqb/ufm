# UFM 通用 CAN 上位机 — 升级页面第一步

**仅限独立 CVM0146 EVB，无实车或功率负载。** 当前完成产品选择、双 SREC 文件预检、APP-only 虚拟 CAN 下载和测试页基础框架。FlashDriver 的实际地址、链接契约、装载/执行授权及双产物升级协议尚未定义；不执行、不传输 Driver。真实升级入口和应用层真实下载方法均关闭，仅保留经过验证的 EVB 现有只读身份和状态查询。不能将格式通过、APP-only 模拟或 CRC32 当作安全认证和真实刷写证据。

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

测试 Tab 仅现有只读身份和许可；F189 是 V1 协议版本，不是 APP 软件/Boot 构建版本。扩展会话、EOL、软件版本读取分别待产品定义或 DID 契约，因此明确禁用。

升级进度只表示本次两文件预检和 **APP-only 仿真**；100% 仅在模拟端最终提交成功。取消/超时不自动重发、续传、切电或远程复位。

通信日志在实际 python-can 收发边界打点：`[HH:mm:ss.mmm] CAN_TX / CAN_RX ID=0x... DLC=... HEX`，本机观察时间，不是控制器硬件时间戳；TX 在 send 返回后记日志，RX 在读取到帧时记日志，并丢弃本地 TX 回响。Qt 使用限长队列、定时批处理和限长可见文本，出现队列溢出明确报数量。虚拟 CAN 截图/日志不是实板证据。

## 后端职责

- product_profiles.py / products.json：校验并选择配置。
- srecord_image.py：独立 SREC 格式解析，不执行数据，不进行 Driver 合格判定。
- firmware_image.py：CVM0146 APP 预检及 CRC32。
- boot_protocol.py：python-can CAN I/O 适配、可配置 host IDs、can-isotp 与 udsoncan V1 客户端；真实会话的下载方法也拒绝。
- simulation.py：虚拟 ECU APP-only 模型。
- main.py：Qt 下载/测试页、有限日志及 worker 生命周期。
- selftest.py / upgrade_selftest.py：V1 及本页离线回归。

V1 仅为当前 APP 模拟使用，物理 CAN 标准帧 8 字节零填充，库负责 SF/FF/CF/FC/SN 与 P2/P2*。既有 DIDs 22 F189、22 F1A0；模拟会话和下载 10 02、34 00 44 + 地址/长度、36 seq/data、37 CRC32；不新增任何 Driver 装载、执行或双产物真实协议。真实 CAN 后端没有公开所有 Kvaser 溢出标志；仅只读查询仍需独立台架验收。

## 离线验收

```powershell
.\.venv\Scripts\python.exe selftest.py
$env:QT_QPA_PLATFORM='offscreen'
.\.venv\Scripts\python.exe upgrade_selftest.py
.\.venv\Scripts\python.exe main.py --smoke
```

只提交源代码、产品 JSON、依赖声明及文档；不提交本机虚拟环境、构建产物、日志、截图或厂商 DLL。
