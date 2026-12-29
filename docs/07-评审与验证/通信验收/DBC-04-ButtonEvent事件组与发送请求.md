# DBC-04 ButtonEvent 事件组与发送请求

2026-12-29 · CVM0146 EVB · Body Demo · CAN0 标准帧 0x181，DLC 6

## 1. 应用接口

一次按键边沿只提交一份完整事件。以前分别写入四个 RTE 字段再请求发送，中途失败可能留下半份新值。现在沿用 demo_event 作为产品入口，局部组贯穿本次调用。APP 不负责打包或重试。

~~~text
body_events_publish       消费边沿并分配发生序号
  demo_event              局部 app_button_event_t
    comm_event_send       检查产品通信是否就绪
      app_signal_request_button_event
        检查四个成员并转换为本次局部编码值
        dbc_request_can0_button_event
          DbcComm_SendByIndex → 同步打包 → canif_send
        仅受理时更新可读记录
~~~

| 成员 | 来源与编码 |
|---|---|
| button_event_id | S2、S3、S4 对应 0、1、2，占字节 0 低两位。拒绝 INVALID |
| button_event_action | RELEASE 为 0，PRESS 为 1，占字节 0 的位 2 |
| button_event_seq | 字节 1。每个边沿加一，255 后回到 0，拒绝不回退 |
| button_event_at_ms | 字节 2 至 5，小端毫秒时标，来自边沿处理轮次 |

app_signal_request_button_event 返回 true 表示软件受理。驱动忙而 CanIf 有空间时，已入队的帧仍可稍后发出。队列满、离线、禁发或参数非法返回 false。上层按原策略增加饱和拒绝计数并放弃该边沿，不对同一事件重新请求。事件失败不回滚本地控制。硬件完成和对端接收需另外验证。

## 2. 数据所有权和生成边界

- 仅 Body Demo 的 config/signals.json 新增 button_event。周期 0 配合 drop，周期发送组仍要求 keep_last。所有线字段必须在同一组内有映射。组配置校验与使用方法见 [工具说明](../../../tools/can_dbc_tools/README.md)。
- 生成 app_button_event_t、请求接口与适配器。撤销该组四个散写函数及无参数的 can0_button_event_send。四个读接口保留，首次受理前无效。合法值与上次相同也允许重新请求。
- 复用 DbcComm 的同步打包回调。绑定层以一个指针短暂借用局部编码结构，回调取走一次后立即清空。禁发等跳过回调的路径也清空。空闲时即使按索引直接发送也无法取得旧载荷。只允许同一前台顺序调用，不支持并发和重入。若改为异步打包，须重新设计载荷寿命。
- 软件受理后才复制到原始报文和 RTE 记录。未增加组镜像、动态分配或第二个事件队列。原始报文工具接口不能替代本次请求的四个字段。CAN Driver、CanIf、DbcComm 源码及原生编解码器均未修改。

## 3. 主机及目标构建

- 工具链 68 项通过，包含生成接口、缺成员、重复成员、周期策略、原始字段回填与跨组校验。三个产品执行 check 均与生成物一致。
- Body Demo 在普通和短枚举 ABI 分别执行同一批场景，两套轨迹一致。普通配置 52 项、受管 46 项、冷启动探针 30 项、网络生命周期 8 项，合计 136 项。TurnLamp 2 项通过。
- 重点场景含空指针、非法 ID/动作、队列满、离线、禁发后重开、直接按索引请求旧事件、有效载荷被调用者修改后的队列副本、序号和时标最大值后提交零值。主机覆盖按下和松开，硬件故障不从主机结果外推。
- 独立副本使用 evb_body_demo.config，Keil AC6 重建 0 错误、0 警告。Code 124028、RO 3448、RW 1088、ZI 9940 字节。RTE store 200 字节，单个同步借用指针 4 字节。无 NVM、UDS 或 NM 探针。未测整机栈峰值。

## 4. 一次烧录与 CAN 实测

烧录前两次备份一致，与 DBC-03 留板镜像核对通过。首次预检将 0x400 当成跨产品固定字段，检查失败时尚未烧录。链接映射显示该处为 adc_init.clock 常量，已按 Body Demo 的历史镜像核对 20 字节，并再次双读原程序区。一次 loadfile，覆盖范围内保留 HEX 未定义的 1424 字节。烧录后 1 MiB PFlash 与预期逐字节一致，保留本次镜像。

Kvaser 两路均为 500 kbit/s。SWD 重连时 J-Link 自动复位，以下时标相对此次启动。确认按键已稳定松开后，依次将 keys 中各键上次确认的 pressed 置 1，使下一轮从真实松开电平识别出 RELEASE。地址依据本次 MAP 和 DWARF，未改引脚电平。重复执行 g 时 J-Link 提示 CPU 已在运行。三次注入前状态均为已使能、未按下，结束后 pressed 全为 0，借用指针为空。

| 事件 | 0x181 载荷 | 解码时标 |
|---|---|---|
| S2 松开 | 00 01 A1 00 00 00 | 161 ms |
| S3 松开 | 01 02 01 02 00 00 | 513 ms |
| S4 松开 | 02 03 61 03 00 00 | 865 ms |

共采集 174 帧，错误帧 0。三条事件均为 CAN0 标准数据帧，DLC 6。初始观察窗和最后 1.2 秒无事件重发，0x182 最终序号为 3。此次未人工操作实体按键，未在板上验证实际按下、防抖全过程、队列满或物理故障，未做 Bus-Off 和带载测试。

## 附录　参考与复查

[AUTOSAR COM R24-11 §7.3.3.1.2](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_COM.pdf#page=40) 区分信号组更新与 I-PDU 触发策略。对照本地 classic-platform-master/communication/Com/src/Com_Com.c 的 Com_SendSignalGroup（组复制及触发条件）和 as-master/infras/communication/Com/Com.c 同名函数（整组复制）。UFM 选择显式一次请求，不实现完整 AUTOSAR 传输模式或重复机制。

本机证据位于 outputs/dbc04-evb。final 下按配置保存双 ABI 结果，build.log、load.log、edge.log、traffic.json、board.log 分别记录编译、下载、内存操作和抓包。result.log 是首次预检中止记录。

- HEX SHA-256 为 39b9890bda415e220b1851dfc8bc8cc68ae13be69346ac2ff8b33be08154ce64。
- 全区回读 SHA-256 为 5d733bd8b0cbef2ee2e353deb705eb707a6b8694d756dff93e26ede3827cc608。
