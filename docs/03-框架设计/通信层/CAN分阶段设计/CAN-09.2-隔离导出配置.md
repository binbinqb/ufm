# CAN-09.2　隔离导出 Can 与 CanIf 配置

[阶段索引](README.md) · [上一阶段的配置模型和参考依据](CAN-09.1-硬件对象与报文配置预览.md)

本批将同一份预览模型导出为四个候选文件。当前产品继续使用手写绑定和原来的启动顺序。工具不会自动安装过滤器、切换工程或烧录。

## 1　怎么拿到文件

工作台打开已保存的工程，进入“CAN 硬件预览”，核对诊断来源和每口 RX 预算，点击“导出候选 C/H”，选择仓库的 outputs 子目录或仓库外的新目录。状态栏给出实际目录。原“生成 C 代码”继续维护原有 DBC 和应用绑定。

在仓库根目录可执行等价命令。这里特意选择预算 5 演示无损合并，默认预算仍为 16。

~~~powershell
python -B tools/can_dbc_tools hardware-export src/tasks/cvm0146_evb/config/cvm0146_evb.json --rx-budget 5 --uds auto -o outputs/can092/evb
~~~

| 先打开哪个文件 | 核对内容 |
|---|---|
| can_cfg.h | 每路 RX/TX 数量、标准或扩展 ID、报文名称、DLC、来源及 RX 槽号。常量是纯总线 ID，格式写在名称中 |
| can_cfg.c | 按邮箱顺序列出 can_filter_t 数组。扩展帧在 cid 加 CAN_CID_IDE。标准掩码不预移位，IDE 和 RTR 都比较 |
| canif_cfg.h | 端口及路由数量、表的声明、需要产品提供的回调。受管配置尚未定义所有权，候选显式阻止该组合编译 |
| canif_cfg.c | 每口静态队列所在的端口表、诊断失败入口、逐 ID 精确路由和每口独立 DBC 接收边界 |

**沿着一条收报文查**　CAN0 的 0x100 和 0x110 均标为 MB2，驱动过滤器为 0x100 / 0x7EF。CanIf 仍用两条标准数据帧精确路由，软件掩码均为 0x7FF 加 IDE、RTR。两条路由共用 CAN0 业务开关的边界，CAN1 使用另一份。诊断帧不借用 DBC 边界。DLC 仍由上层协议核对。

**沿着一条发报文查**　CAN0_TX_STD_7E8 对应诊断响应，使用共享 TX 区 MB16～31。该清单不强制发送白名单，也没有给每个 TX ID 新增一份运行时描述。

## 2　导出保护

- 先在内存完成工程解析、分组和文本生成。预算不足、诊断冲突或工程无效时不发布。
- 每次生成在指定父目录下建立 can-hw-加内容摘要的子目录。先写同卷临时目录，再整体改名。相同内容复用原目录，内容变化生成新目录，原结果仍可复查。
- 已有同名目录必须四个文件逐字节完全一致。额外文件、手改内容和链接冲突均拒绝覆盖。禁止直接写入产品生成目录，仓库内输出限定在 outputs。
- 预算和诊断选项为本次输入，未保存到工程。复核时保留命令行和工程版本。复制工程后须重新核实自动诊断来源。

## 3　接入前仍需处理

1. 普通通道的滤波安装应在控制器初始化成功后、CanIf 挂接接收回调前完成。安装失败须撤销该口资格，不能默默恢复全收。当前候选只提供表，不执行安装。
2. TurnLamp 纯 TX 生成零条 RX 路由和空路由指针，不生成空数组。现行 filt(NULL, 0) 会全收，canif_init 仍尝试注册 RX。硬件禁收需另改驱动与绑定，不能从零路由推断。
3. EVB 手写配置中还保留故障统计、必需口计算、诊断地址和其他接口。Body Demo 的 receive 是产品内部函数。接入前拆出手写逻辑、明确回调适配，保证每口只有一份可写队列。不得用候选直接覆盖同名文件。
4. 当前仅导出 ID、过滤、端口及路由。位时序、产品许可、CanSM 和 CanNm 配置不在本批范围。逐 ID 分发增加路由数，正式接入时比较 MAP 和前台分发耗时。

## 附录　验证与复现

基点 206daa9 加当前工具改动。[生成器](../../../../tools/can_dbc_tools/can_dbc/hardware_export.py)、[导出测试](../../../../tools/can_dbc_tools/tests/test_hardware_export.py)、[真实 CanIf 路由测试](../../../../tools/can_dbc_tools/tests/hardware_routes.c)。

~~~powershell
Set-Location tools/can_dbc_tools
python -B -m unittest discover -s tests -p 'test_hardware*.py' -v
~~~

- 预览与导出共 10 项通过。覆盖重复生成、改动保护、发布失败清理、非法预算、稀疏口、纯发送和未保存工程。
- GCC C99 严格编译 EVB、Body Demo、TurnLamp 和 Product B 四套候选。EVB 额外链接真实 CanIf 和 CanBuf，注入诊断、标准与扩展数据帧。核对通道隔离、RTR、错误 IDE、未配置 ID 和诊断先命中时的边界推进。控制器和上层回调为主机替身。
- 无头 Chrome 使用实际 WebApi 和模拟目录选择，验证预算切换、导出、失败禁用及通道定位。未启动原生文件选择器。工作台与 CLI 得到相同的 EVB 目录 can-hw-8ce65080392171f8。
- 使用归档 EVB 预设的包含路径、宏和当前头文件，ArmClang Cortex-M4 单独编译两个候选 C 文件通过。未链接正式产品或上板。
