# U4 · 公共 UDS 单作业生命周期

2026-12-30 · binbina · 隔离候选；产品接入归 U5/U6

## 设计边界

当前 U3 工程的免按键升级行为不变。U4 在 UDS core 内提供一个可选请求所有者，保留 Uds_ServiceType 四字段 ABI、服务分配、SID 长度检查、功能寻址 NRC 抑制、SPR、旧只读单帧回复保留和旧 S3 顺序。Uds_ParamsType 尾部仅增加 caller-owned job 和配置指针；未配置的旧产品只增加一处运行时指针，不分配作业状态或额外 payload。未改业务 DID、服务专用状态机、Boot PFlash、APP 复位、SDK/reg。

~~~text
配置为空: Uds_Run -> IsoTp_Poll -> 原 dispatch / SF retry

配置作业:   dispatch -> service gate -> Uds_JobBegin
                      retain original UDS payload (physical, no SPR)
                                    |
             deadline / admission -> one step / retained SF retry
                         |                           |
              cancel (unknown, no replay)      accepted 78 -> renew P2*
                         |                           |
                    discard SW RX             terminal accepted -> release
                         v
                 product cancel hook
~~~

同步 submitted hook 在 ISO-TP 单帧接受后、下一轮 RX/Poll/TX 之前触发。该事件只是软件适配器接受，不保证控制器实际完成。U5/U6 使用既有 evb_link_confirm_tx 等真实完成边界，false 表示不确定并撤销，禁止重放原作业。新 FF 可能在 ISO-TP ingress 自动产生 FC，因此产品在 Uds_JobActive 为 true 时应于 driver/raw RX 边界丢诊断帧。UDS core 仍丢除忙期半包/完整软件 RX，保留原请求；不撤回已接受的硬件 CAN 帧。

## 时间与权限合同

- admission 返回 0 或具名 NRC，仅由产品决定实际准入条件，不能称为量产鉴权。处理正常服务前校验；活动作业每步前、step 返回后及 SF accepted 后重新检查。若在 adapter 内撤权则取消，不触发 submitted hook 或 P2* 续期。断链及代际由产品先撤销资格，再 Uds_Abort。
- P2 起点为请求进入 dispatch；P2* 仅由实际被 transport 接受的 78 刷新。另有独立 job total cap；缓存响应的重试也受 P2 约束，同一毫秒不重复重试，只有明确 INPROGRESS 可重试。迟到接受的帧可能已经在硬件，核心不重发、不宣称完成，撤销产品作业。
- 采用现有 ISO-TP getTimeMs 单调时间源，step 与 adapter 返回后重新读取；仍需要产品提供真实经过时间。若硬件忙期间 SysTick 停计，纯软件无法证明物理时限；最坏 Flash/WDG 时序仍用既有 Boot 产品计数和实板证明。
- S3 在 opt-in 空闲受保护会话先判定再收新请求；活动服务使用自身有界寿命，终态提交后重启 S3。主动 Uds_Abort 或取消清会话、安全等级、软件请求和保留回复，调用产品 cancel。默认会话中 S2 等产品资格仍由产品 gate 负责。cancel 不回滚已写介质、不取消已提交的硬件帧。
- ISO-TP 只增加 IsoTp_IsSending() 只读查询现有软件多帧 TX 状态，不修改驱动/邮箱/传输状态机，不把 false 当作总线完成。作业不得抢占旧同步 MF。

## 修改文件

| 文件 | 职责 |
|---|---|
| src/mid/uds/stack/uds.h | 可选配置/独立作业存储、结果/取消、公开 Begin/Active 接口 |
| src/mid/uds/stack/uds.c | 序列化、期限和提交/取消管理；legacy 路径保留 |
| src/mid/isotp/isotp.h | 软件发送状态只读接口 |
| src/mid/isotp/isotp.c | 只读取现有软件发送状态，无传输行为改变 |
| tools/can_dbc_tools/tests/uds_job.c | 实际协议栈+假 CAN adapter（无 Flash/量产授权） |
| tools/can_dbc_tools/tests/test_uds_job.py | 双容量编译运行 |

精确前像、候选摘要见 u4-file-manifest.json。未改正式工程、SDK/reg、台架或 Git。此前冻结的 U3 工程、旧业务和升级流程保留。

## 验收

| 检查 | 结果 |
|---|---|
| 新 Job Host + 现有 UDS shared/elapsed | 三项通过；实际 ISO-TP、默认容量 4096/512 和约束容量 258/8。覆盖重试不重派服务、原请求保留、忙帧、物理/SPR gate、同步现有多帧TX不被抢占、P2/P2*/total/S3、授权撤销、发送后迟到/撤权和同步提交事件。 |
| Boot 既有 Host | 31/31，包含原历史只读角色及 Host-only 事务原型。原型仍故意以无 job 配置的旧路径证明历史缺陷，不用于生产。 |
| Bootloader AC6 6.24 | 0E0W，42672 B，ID 46AFDE0F。与 U3 BIN 除版本记录外完全相同。最终单一 guard 只改变未链接的 uds.c，Boot 未另重建。 |
| APP AC6 6.24 最终重建 | 0E0W，40624 B，ID 86E10DA5。Code38200、RO2320、RW84、ZI4856 B；相对 U3 镜像 +1080B，RAM +8B，无新增常驻大缓冲。 |
| 旧 CVM0146 EVB | 用现有 configs/cvm0146.config、Make prj 独立再生成并真实 AC6 重建 0E0W；实际编入 UDS 10/22/3E 及 ISO-TP，最终 Code230772、RO13332、RW2624、ZI22468 B。 |
| 配对和冻结 | APP/Boot 500000 bit/s、0x7E0/0x7E8 离线共享输入通过；6候选摘要和live前像一致。SDK/reg无改动。 |

日志：U2/u4-final-bootloader.log、U2/u4-frozen-app.log、U4-prep/evb-generate.log、U4-prep/evb-frozen.log。生成 EVB 工程时旧 Python 脚本已有转义语法提示，本轮未修改。最终 AC6 为0错误0警告。

U4 测试包含模拟时钟及模拟 CAN adapter，未操作实际台架，没有开启任何生产产品 job 配置。后继 U5 用原独立 APP 免按键序列和真实 TX 完成窗口接入，U6 复用既有 Boot 事务；物理时序、中断期间实际时间、断链恢复及完整升级仍按后续实板验证。

## 合入
GPT-6.2 Astra High 和 GPT-6.2 Sol High 双独立复审通过。最终6文件前像、候选及合入后 SHA256 逐文件一致；原件备份。U4 仅公共基础机制，未修改业务、不实际启用异步产品、不进行板测；下一阶段 U5/U6 分别接入。
