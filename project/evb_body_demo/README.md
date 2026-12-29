# CVM0146 EVB Body Demo

[DBC-08 状态加发与周期切档](../../docs/03-框架设计/通信层/DBC-08-周期状态加发与切档.md)：CAN0 ButtonState 在 LOCAL 下 100 ms、REMOTE 下 50 ms，切换模式加发最新状态。ButtonEvent 仍仅代表一次真实边沿。

[DBC-04 ButtonEvent 事件发送验收](../../docs/07-评审与验证/通信验收/DBC-04-ButtonEvent事件组与发送请求.md) 记录事件组配置、拒绝策略和台架验证。

[CAN-13 六模块配置](../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-13-六模块配置与生成.md)　普通生成已包含条件编译的 NM 矩阵，配置源为 config/evb_body_demo.json。默认构建不启用探针。

[CAN-12 受管 NM 台架](../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-12-受管网络停机与本地重开.md) 使用 managed 预设叠加 NM 探针。CAN0 在 4 秒释放、9 秒重新请求并持续发报。仅限隔离台架。

[CAN-11 隔离 NM 探针](../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-11-CanNm协议与双路台架.md) 仅供台架，启用后 CAN0 启动会发送 0x510，默认产品关闭。

[CAN-10 启动与验证](../../docs/03-框架设计/通信层/CAN分阶段设计/CAN-10-收发器与受管通信协同.md) 记录普通版 STB 回读和受管版业务权限。受管业务只在 com_m_get_access 查询成功且返回 COM_M_FULL 时开放。

本示例把两路 Classic CAN、三只单色 LED、一个 RGB PWM 组、三个按键和三个 ADC 信号连成一条可重复验证的产品路径。它是独立产品，不替换 TurnLamp，也不依赖 CanNm、CanSM、ComM、诊断或非易失存储。仅用于独立 EVB，不用于实车或功率负载。

## 谁负责什么

~~~text
CAN0/CAN1 ISR → CanIf 软件队列
                   ↓ 前台 dispatch，按端口 fence 过滤旧帧
DBC 定长/范围/超时 → 生成 RTE 完整发布一组命令
                   ↓
S2/S3/S4、POT → body_app 决定控制源、请求、闪烁相位
                   ↓
board_io 写 LED/PWM，区分请求、驱动接受和 GPIO pad 读回
                   ↓
demo_signals → 生成绑定 → DbcComm → CanIf → CAN0/CAN1
~~~

- `main.c`：`body_demo_init()` 先建本地 I/O，再检查所需两路 CAN。CAN 不就绪不装 CanIf 回调，但不妨碍本地控制。`body_demo_run(now_ms)` 使用无符号毫秒差；同一 tick 的重复调用仍收发，不重复采样按键或生成事件。
- `board_io.c`：单色灯为逻辑量；取样、写受理、pad 读回独立。ADC0 管 POT1/VBAT，ADC1 管 POT2，读取真实 scan 计数与电压；RGB 的 MFT2 只初始化一次。没有光学或负载反馈。
- `body_app.c`：20 ms 消抖、LOCAL/REMOTE 切换、授权恢复、独立灯组/RGB 闪烁与仲裁。应用只读已发布的 RTE，不重新解析 CAN payload。
- `comm.c`：每通道独立状态与 RX fence；同时观察 pre-RX 和 post-TX 错误与总线代际，保存许可中断。只有该文件知道帧路由，另行规划的网络管理不在这个示例里。
- `demo_signals.c`：写本产品拥有的 TX 字段，事件须完整写入后才尝试一次显式入队。软件受理不是控制器发送完成，也不是对端执行。
- `config/` 为生成输入；`generated/` 是可再生代码。修改字段须改 DBC/绑定配置并复核黄金字节，不能只改生成的 C。

## 三组可观察场景

| 场景 | 操作或输入 | 期望 |
|---|---|---|
| 本地单色与按键 | 上电释放 S2/S3/S4 各稳定 20 ms；按 S2、S3 | 分别翻转红、绿灯；蓝灯仅当两者均 ON。按住不重复触发。失读不合成 release，恢复后重新以释放武装。 |
| 本地模拟量与 PWM | POT1 调亮度，POT2 转过 1667 mV、3334 mV | 亮度取整到 0–100%，颜色 R→G→B；任一路不可用时请求全 OFF。VBAT 使用板级 gain，不二次乘系数。 |
| 双网远程 | S4 切 REMOTE；CAN1 收 ALLOW，再分别收 CAN0 灯命令和 CAN1 RGB 命令 | 两组独立满足资格后才执行。CAN0 异常只使远程单色灯 OFF；CAN1 异常撤销两个组的许可。回 LOCAL 后恢复本地锁存，不使用旧远程指令。 |

~~~text
切换到 REMOTE / CAN1 权限断档
  → 安全 OFF，等待 fresh ALLOW
  → 记录本轮灯/RGB 的 generation（包含同批队列中的命令）
  → 灯/RGB 各自收到此基线之后的新合法命令 → 分别允许远程控制
~~~

- 线上的合法 INVALID 更新新鲜度，但相关通道请求 OFF；不把它计成坏 DLC。BLINK 的 OnMs 大于 PeriodMs 属业务组合错误。灯组内各路共享相位，RGB 有独立相位，重复同一参数不重启。
- GPIO 故障可观察为 FAULT；已确认的目标与 pad 不同才报 MISMATCH。PWM 运行写失败分别尝试三路关断，失败的通道仍为未知（255），不能报告全部已关。ADC 不可用值为 0xFFFF，质量区分 NEVER、ERROR 与 STALE。
- 共享时间边界：200/300 ms 到期即不可用，同批 DENY→ALLOW 也产生断档。已提交给控制器的帧不能靠软件 fence 撤回。

## 报文速查

| 总线 | RX | TX（周期 ms） |
|---|---|---|
| CAN0，500 kbit/s | 0x120 LampCommand，200 ms 超时 | 0x180 LampState (50)、0x181 ButtonEvent (仅事件)、0x182 ButtonState (LOCAL 100 / REMOTE 50，模式切换加发) |
| CAN1，500 kbit/s | 0x220 RemoteAuthority、0x221 RgbCommand，均 300 ms 超时 | 0x280 RgbState (100)、0x281 AnalogState (100)、0x282 Heartbeat (500) |

模拟量 raw 单位为 mV：例如 POT1=1234，POT2=4660，VBAT=12000，均有效时，0x281 为 `D2 04 12 34 E0 2E 15`。其中 POT2 为 Motorola 字节序。0x181 只在按键边沿请求一次。body_events_publish 按 S2、S3、S4 顺序为每个边沿递增发生序号。demo_event 构造完整局部载荷，comm_event_send 检查就绪状态后调用 app_signal_request_button_event。软件拒绝时累计饱和拒绝次数且不补发，下一事件的序号可能跳变。ButtonState 仍报告当前状态和发生序号。四个事件成员的读取接口只返回上次受理记录，首次受理前无效。

## 构建与验证边界

在仓库根目录执行以下命令（在独立工作副本运行，避免覆盖正在使用的 build）：

```powershell
python -B tools/can_dbc_tools validate project/evb_body_demo/config/evb_body_demo.json
python -B tools/can_dbc_tools generate project/evb_body_demo/config/evb_body_demo.json
python -B tools/can_dbc_tools check project/evb_body_demo/config/evb_body_demo.json
python -B scripts/prj.py cfg evb_body_demo.config
python -B scripts/tkconfig/cfgc.py .config autoconfig.h
python -B scripts/prj.py check .config
mingw32-make prj SHELL=bash PYTHON=python
python -B project/evb_body_demo/refresh_keil.py build
```

在 Keil 打开 `project/evb_body_demo/evb_body_demo.uvprojx`，执行 Rebuild；预期输出 `project/evb_body_demo/obj/evb_body_demo.hex`。也可使用已安装 UV4 的命令行 `UV4.exe -r project/evb_body_demo/evb_body_demo.uvprojx -j0 -o build/evb_body_demo-keil.log`（安装路径按实际环境）。`generated/ulp/config.h` 由 refresh 脚本更新，不是 DBC 生成件。使用本产品 DBC，禁止混入默认 EVB 的基础示例、Flash/NVM 测试或另一应用的 main。实际测试结果以当前候选源/固件对应的验收记录为准。Host 可验证逐毫秒超时、故障注入和状态机，但不能证明实际接线、光学亮度、VBAT 标定或真实功率输出。实板仅验证获批的单板、正常 ACK 的 CAN0/CAN1 和板载 I/O，不擦写 DFlash/EEPROM。

## CAN-09.3 正式配置

普通和托管模式共用 generated/can_cfg.c/h 与 generated/canif_cfg.c/h。修改 config 下的 DBC 或工程方向后，按下方命令重新生成。保留 hardware_profile 为 evb_body_demo。

```powershell
python -B tools/can_dbc_tools generate project/evb_body_demo/config/evb_body_demo.json
python -B tools/can_dbc_tools check project/evb_body_demo/config/evb_body_demo.json
```
