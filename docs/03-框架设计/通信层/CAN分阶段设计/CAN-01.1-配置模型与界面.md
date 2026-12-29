# CAN-01.1A/B 配置模型与工具界面

[阶段索引](README.md) · **目标设计**。当前工具已解析 DBC 方向和生成绑定，尚未生成本文的 can_cfg.c/h。交互原型只在内存修改样例。

## 01.1A 配置从哪里来

产品选择物理通道、位时序、ECU 节点和协议。工具按通道合并已启用的 DBC 报文、诊断地址、NM 及原始报文，生成 RX/TX 清单，再规划过滤和邮箱。报文身份至少包含通道、IDE、ID、RTR。方向与所属协议用于检查冲突。现有 DbcComm 同通道同数值 ID 仍会拒绝，硬件模型支持 STD/EXT 同数值不代表绑定层已支持。

| 输入 | 生成目标 | 责任 |
|---|---|---|
| 波特率、采样点、模式、邮箱预算 | can_cfg.c/h | 每路 const 配置、RX 规则、TX/RX ID 常量和来源注释 |
| DBC 节点和人工覆盖 | 原有编解码、Binding | 周期、超时、DLC、信号映射只维护一份。关闭的报文不进清单 |
| 协议端点及路由优先级 | canif_cfg 静态部分 | 精确诊断、未来 NM、DBC 路由。保留手写故障采样和回调 |
| 发送确认与专用槽 | 可选 TX 映射 | 普通报文不复制完整运行表，能力未验证时阻止启用 |

[EVB 工程](../../../../src/tasks/cvm0146_evb/config/cvm0146_evb.json)的 reserved_ids 只防冲突，不能推断收发方向。启用 UDS 时，从[协议绑定](../../../../src/tasks/cvm0146_evb/canif_cfg.h)纳入 0x7DF、0x7E0 RX 和 0x7E8 TX。DBC 的扩展帧 EvbDiagRequest 不等同于 UDS。目标模型应将诊断地址收敛为一个配置来源。

## 01.1B 工程师操作

选择产品 → 选择通道 → 核对方向与来源 → 设置独占和规则预算 → 检查额外匹配 → 预览两份文件 → 全工程校验后生成。保留[现有工作区](../../../../tools/can_dbc_tools/can_dbc/webui/index.html)的信号、RTE 和工程操作。原型中 EVB CAN0 上限改为 5 后应显示 0x100/0x7EF，上限 4 时阻止严格方案。Product B 切到 CAN3 关闭唯一 RX 应显示禁用。

## 接入检查

- [工程解析](../../../../tools/can_dbc_tools/can_dbc/project.py)当前每路要求 DBC。未来物理通道清单独立于 DBC 集合。以[Product B](../../../../tools/can_dbc_tools/tests/product_b/product_b.c)验证顺序 [3,0]，CAN3 有 DBC，CAN0 只有诊断。禁止数组下标代替通道号。
- [生成器](../../../../tools/can_dbc_tools/can_dbc/generator.py)需同步调整文件归属、生成标记、Makefile 和工程输入。校验失败不得覆盖上次有效输出。重建两次比较字节，移除通道检查旧产物，保留手写文件。
- 读旧工程时不自动改写版本。正式输出应让工程师仅看 can_cfg.c/h 就能查到两向 ID、帧格式、规则和邮箱。
