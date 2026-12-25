# S3.1-CLK01 固定生产时钟配置真实性专项验收

**2026-12-25 · 现场候选软件与目标构建专项、洁净候选 Host 与目标输入等价均通过，无新实板。** 完成设计和实际代码双审、旧入口 RED、独立完整 Host 57/57、定向及原生补证与五个真实 Keil AC6 目标。洁净发布输入另以独立 31 项相关 Host 和五路实际生成输入等价验证；两链均不代签 Git 远端发布或实板。

## 1. 任务及范围

设计基线为 CLK01 V2 双审稿，正式设计见[时钟配置真实性设计](../../03-框架设计/基础与运行/时钟配置真实性设计.md)。延续[S0–S2 单平台验收](../平台收缩验收/S0-S2-CVM0146单平台验收.md)与[RST01](RST01-CVM0146复位快照验收.md)实际基线。固定 FIRC PLL 名义 120 MHz；16 MHz、32768 Hz 为既有名义参考字段，不是启用外时钟或测得频率。

实际修改 6 生产/工具文件及 1 测试文件。SystemInit、SDK/reg、time_cm4、原厂启动、已有外设消费者及五 preset/defconfig 不改。没有增加时钟运行模块、外部时钟生产选择、动态调频或新寄存器控制路径。

## 2. RED：实际旧入口问题复现

冻结旧输入，在独立副本执行真实 cfg/cfgc/check、Make dry-run，得到以下结果：

| 旧行为 | 实际证据 | 风险 |
|---|---|---|
| CORE_MHZ=60 | cfg/cfgc/check 均退出 0 | 实际仍请求 120 MHz，后期时基门可能拒绝 |
| WITH_HSE=y | cfg/cfgc/check 均退出 0 | 配置声称的功能没有硬件启用映射 |
| STACK/HEAP=800,_USE_EXT_OSC_ 类非法文字 | 两组各 cfg/cfgc/check 均退出 0 | dry-run 产生含逗号附加宏的编译/链接命令 |
| 外部 def-y=_USE_EXT_OSC_ | CLI、普通环境、make -e 均 dry-run 退出 0 | 可引入外部源宏，覆盖或污染正常内部定义 |
| 旧 header 与 .config 错配 | 真实 check 退出 0 | 生成器与 C 编译读取不同值 |

这组证据来自实际旧工具运行和命令展开。没有编译或烧录非法配置，也未测试外部晶体硬件。合法 cfg/cfgc 是同批控制项，不作为失败样本。

## 3. 最小修复与双审

| 修改位置 | 实际改动及原因 |
|---|---|
| src/cpu/Kconfig | 固定显示与 define_bool/define_int 表述生产 profile |
| Makefile | 在首次 optional include 前拒绝外部 def-y，保留内部递归与普通 += |
| scripts/platform_config.py | 共享固定配置、头对象宏与 HEX token；模板和 Keil C/ASM 保护宏检查 |
| scripts/prj.py | 在 cfg、check、save-config 与目标模板准入调用既有共享检查 |
| TurnLamp / Demo refresh | 写产品文件前复核真实头与目标工程 |
| test_platform_build.py | 增加实际配置、原生 Make 与 refresh 反例 |

六生产、一个测试最终输入均经独立静态功能/规范审查。保留原 cfgc/Tk 两种合法头格式，STACK/HEAP 只限制裸 HEX 文字与一致性，不固定容量或增加运行策略。实际 Keil target/group/file 的 Define/Undefine 和明确的 MiscControls -D/-U 被检查。该工具入口不是任意编译命令或手工 XML 的完整沙箱。

## 4. 实际软件与工具验证

### 4.1 独立定向验证

| 实际检查组 | 拒绝反例通过数 |
|---|---:|
| cfg 写前 | 39/39 |
| check/header | 31/31 |
| save-config | 22/22 |
| 外部 def-y | 6/6 |
| 两个现有真实项目 refresh | 46/46 |

最终精确输入的独立定向脚本运行 38.25 s。五 preset 的 cfgc 同路径生成头字节相同；实际 Tk 同路径有效宏集合完全相同，固定 Kconfig 显示注释导致 .config/头文本不同。不得把 Tk 文件文本差异描述为完全字节一致，也不得将 cfgc 裸数和 Tk 括号/0x 格式跨路径强行比较。

作者早期两个实际 Host 方法通过（134.677 s），另三方法通过（119.140 s）；后二批运行开始于最终 object-like 头字面微修前。本轮最终微修另有两个真实 CLI 对函数式/无分隔对象宏拒绝、两个实际项目头/XML 与模板正例通过。该早期结果仅作为形成修复的证据，最终 SHA 由独立验证覆盖，不能合算成独立全量 Host。

### 4.2 实际 native 补证

两个具体产品分别使用合法不同容量 `9a0` 和 `1B00`，经实际 Tk writer → check → native Make → Cads/Aads/LDads → refresh，保持对应的编译和链接定义，不将可配置容量固定为原 800/1000。

| 验证 | 实际结果 |
|---|---:|
| TurnLamp、EVB Body Demo 非默认容量完整生成与 refresh | 2/2 |
| 两产品错误实际生成头（固定值错误/缺失、容量错配/表达式） | 10/10 拒绝 |
| 两产品 group 检查（Cads/Aads、正确/错误值重复定义） | 8/8 拒绝 |
| 实际 native 模板注入保护宏（正确/错误 CORE 值、_USE_EXT_OSC_=0）| 6/6 拒绝 |

补证耗时 180.977 s，拒绝前后相应输出不变；未改变冻结源/测试输入。无界面 Tcl writer 仅为实际工具流程，并非实际 GUI 人工点击/设备验证。补证和独立定向结果独立记录，不相加冒充全量套件。

### 4.3 独立全量 Host

独立原生 unittest 全量单次执行 57/57 PASS，实测 946.160 s，外层进程用时约 948.953 s。最终 6 个生产/工具文件与 1 个测试文件运行前后 SHA 完全一致。真实 Tk writer / 原生 Make 及内部、外部启动模型均通过；外部启动模型只是 Host 验证，不是生产时钟源新增或硬件实测。早期混合探索运行曾发生候选输入修改，故该次不签核；只使用最终独立重跑作为全量证据。

现场 DBC 总套件既有 36/42（2 failure、4 error）本专项未复跑，不称已有六项问题已消失。洁净发布输入独立验证见 §7，不使用现场 57/57 代签其测试。

## 5. 真实 AC6 五目标

执行隔离副本的五个真实 Keil ARM Compiler 6 目标构建。全部使用已签核最终七个输入，除 CLK01 对工具端保护规则的改变外，实际选入 C/ASM 与对应现场 RST01 目标、配置生成头、项目编译 XML、linker 均逐字一致。

| 目标 | 实际编译单元 | Error / Warning | Code / RO / RW / ZI（B） |
|---|---:|---|---|
| CVM0146 EVB | 118 | 0 / 0 | 225668 / 13552 / 2624 / 23116 |
| TurnLamp | 81 | 0 / 0 | 89472 / 2552 / 480 / 9548 |
| EVB Body Demo | 84 | 0 / 0 | 121856 / 3508 / 1080 / 10524 |
| EVB Body Demo managed | 86 | 0 / 0 | 128940 / 3556 / 1168 / 10544 |
| EVB Body Demo cold probe | 90 | 0 / 0 | 147592 / 5016 / 1168 / 10940 |

五路 HEX、原始 MAP（含 Debug bytes）、Code/RO/RW/ZI 均与对应现场 RST01 目标完全一致。没有新增运行代码、资源减量或硬件行为变化。附录 C 列实际 HEX/MAP SHA。

真实工程的 Cads/Aads 固定定义完全保持：
```text
STACK_SIZE=0x800, HEAP_SIZE=0x1000
HSE_VALUE=16000000, LSE_VALUE=32768, CORE_MHZ=120
MCU_CVM0146FMLQ, START_FROM_FLASH
linker:
--predefine=-D__stack_size__=0x800 --predefine=-D__heap_size__=0x1000
```

没有启用 _USE_EXT_OSC_。该结果证明既有 FIRC 生产路径的编译配置未变，不是物理频率实测。版本头保持对应现场 RST01 的合法既有版本内容，不声称以尚未创建的发布 commit 重新生成版本头。

## 6. 文件保护、并行状态与实板

保护范围中五 preset/defconfig、system_cvm0146.c、time_cm4.c、CPU Make 三宏及 142 个 SDK/reg 文件保持原指纹。独立对照现场 RST01 的 2529 个运行时 C/H/ASM 文件全部逐字相同，无新增或删除运行时文件。根 .config/autoconfig.h/make.env 在本次目标构建前后保持缺省。

目标验证完整前后清单确认日用 build 的 262 个文件中，260 件字节一致。独立 Host wrapper 仅记录整体字节一致布尔值为 false，未持久化逐项运行前指纹。其后独立 S0 与当前文件对比发现的差异，和目标验证的完整前后清单一致。两件 IDE GUI/选项元数据出现并行变化：GUI 元数据的显示相关 leaf 差异共 167 处，另一选项文件仅 Group.tvExp 从 0 变为 1。独立读取核对固件、生成头、编译工程及其他编译输入/输出未变化。五个实际编译都发生于隔离副本。此元数据变化来源未证实，不归因于用户或验证工具，未覆盖或恢复。不能写成 262/262 文件均不变。

现场五个实际目标已证固件等价，本次没有新实板、串口/CAN 或电气测试。正常 POR、A2 FULL、旧责任隔离及实际停止/恢复依然待证；旧 0x0808 拒绝路径未改。外部晶体精度/起振、LSE/RTC、实际 1 ms/CAN 位时序、运行期时钟切换未验证。

无对应的旧 UFM CLOCK 专用驱动可删除；SDK 及外部时钟参考保留。按逐模块归档/清理合同记录本项不适用，不为删除而扩大修改。公开发布依照经授权的可独立回退 Git 单元，正式发布结论另行记录。

**结论：CLK01 现场候选的软件与目标构建专项通过。** 单次独立全量 57/57、独立定向与补证、五实际 AC6 目标以及运行时和原厂受保护范围，均有相应证据。洁净候选复验单列 §7，不用此现场结论代签。两链均未新增实板，不直接代签远端发布。

## 7. 洁净发布候选独立复验

### 7.1 公开输入及独立 Host

以已发布的 RST01 源码版本 `5f22b43` 为基线，仅叠加 CLK01 的 6 个生产/工具文件与 1 个测试文件。六生产文件与本次现场双审最终字节完全一致；测试文件以已审 CLK 差异叠加在此前公开的可移植 RST01 夹具上。附录 D 分列洁净候选七件完整前后 SHA，未纳入其他现场变化。最终测试后完整冻结源清单逐字保持。

| 实际独立执行组 | 通过方法数 |
|---|---:|
| 原生 export | 5/5 |
| 构建配置 | 15/15 |
| 平台入口（含五个实际 Tk writer/clock 检查） | 11/11 |
| **洁净候选本次实际相关方法** | **31/31** |

早期 12 项定向 CLI 作为单独证据，不与本次 31 方法相加。现场全量 57/57 是另一条实际验证链，不能代签洁净输入。没有将此前 DBC 或其他模块的完整套件记作本次洁净重复执行。

### 7.2 五路实际原生生成与目标输入等价

洁净候选执行了真实 cfgc/check/native Make 与对应产品 refresh，核对已实际编译的洁净 RST01 五目标输入。全量潜在 C/H/ASM、inc/lib/obj 与静态 linker 输入共 4986 件，内容相同；实际每路配置及生成头、工作 .config、两 linker 文件与完整选入 C/ASM 清单等价，原始工程 XML 逐字相同。

| 目标 | 本次实际生成选入 C/ASM | 已验洁净 RST01 实际目标证据 |
|---|---:|---|
| CVM0146 EVB | 118 | 0 E / 0 W |
| TurnLamp | 81 | 0 E / 0 W |
| EVB Body Demo | 84 | 0 E / 0 W |
| EVB Body Demo managed | 86 | 0 E / 0 W |
| EVB Body Demo cold probe | 90 | 0 E / 0 W |

CVM0146 EVB 对应之前真实洁净 RST01 的 prebuild 版本内容（发布前 HEAD `93e777d`、固定 SOURCE_DATE_EPOCH=1798101493），版本头也等价，不是为最终 CLK01 提交重新构建的版本。五路完整原始工程、配置头、选入清单与潜在编译/链接输入一致，所以继承[已验洁净 RST01 目标镜像与资源](RST01-CVM0146复位快照验收.md)作为该完整等价范围的既有编译证据。**本次没有对洁净 CLK01 再执行五次 AC6 编译；**现场 CLK01 §5 才是本轮实际五目标重建。

### 7.3 结论和边界

现场候选完整 Host、五目标实际重建均通过；洁净候选 31 项相关 Host 与五路真实原生生成/目标输入等价通过。两链均未新增实板，既有物理资格与电气/时钟精度待验项不因此关闭。无新运行时文件、SDK/reg 改动或需删的旧 CLK 专用实现。本文不代签 Git 交付或下一 TIME/IRQ 单元。

## 附录 A｜现场七件修改输入

下表均为实际冻结 SHA-256，生产与测试分列。

| 类型 | 路径 | 修改前 SHA-256 | 修改后 SHA-256 |
|---|---|---|---|
| 生产 | `Makefile` | `b2bd152a51dc376b4f02f0d144e076704bb94e0f0d386e8361b5b158bb99348b` | `6e08418f899a61f049499682a5b09cc28a848ea0b518ed45b118883424790c82` |
| 生产 | `src/cpu/Kconfig` | `09b794cb3a2427d4fb4356fc0154780c5ca8d3a3874e1a48b3d6a78ce49cb038` | `588f220aee9e62769649fe5d92f111d6aa157fd7253ca0b38b1317e4cadea92c` |
| 生产 | `scripts/platform_config.py` | `6ec8d0b0e45e0d8f3ba416a9d2599ddf5f16cb0de43f04f98a85c19af121e666` | `9ee92b1ee27f5750cba2c33f38f5f0db1139ae1f5ad4925c6fd8c1549f0ca0c8` |
| 生产 | `scripts/prj.py` | `880af0a82bc280c7f5ca9b1ba8d447e6b5d1d92bfad4c5d4d57513e67685ee28` | `4e15fc9ce4472dd38cf2a087d38e2ff0756e5e433d270f96b74da2151939e795` |
| 生产 | `project/turn_lamp/refresh_keil.py` | `7ab34693a0e5089286d14ed459eb487015191e48fa76b46df0784ece15fc219d` | `c3e861a5dfbf19d67bb5c8623ff53a2954aa69a5608374b63f8d03f25f023eb4` |
| 生产 | `project/evb_body_demo/refresh_keil.py` | `f99564543d4dd6986030e28e55364e44427ed38e9b593d394f57c5419d4f8ae2` | `67bdd59eb91e274efe7e08f2e64ea0b90bb7cce78f3b558b2de218633d77c9d8` |
| 测试 | `scripts/tests/test_platform_build.py` | `90797bb35beaa45e2b91b6eafabf777bd5eff0f315297e98ed530345b6c70a21` | `07402148476a4712af87054de527d1858056c8ac3aeca6e8bbc05658f43a0928` |

## 附录 B｜现场本地隔离验收证据指纹

以下为证据类型与指纹；原始路径、日志和记录只在本地保留，不作为公开发布包。

| 证据类型 | SHA-256 |
|---|---|
| 双审设计 V2 | `b59cd68166f1de4be1e484fc2caf3d425c2e9a271a3828807a55400baabcad1d` |
| 六生产输入清单 | `cc9be05365614d3f0018d3e94e08f2a6cdefb3eaea9e81a36b4ca77c13164b48` |
| 一测试输入清单 | `3add48b7580938a16c624a567968fd11b2ff181be0b7e61a652e65461f268556` |
| 旧入口 RED | `e454f1cbf58d57d911873fd3d59ea72565ce04187b25c4af3d3ea952c457f55c` |
| 作者早期/定向汇总 | `70eb4e155448ac74decde33306eb5f3bc7ee7dffa35e06dcc46bd99509797232` |
| 最终 object-like 头边界 | `a0147a560b6c3425e8795d696ad0a827086d0c5909d5044e35ad52d5f8055553` |
| 最终独立定向结果 | `a0396ef8d964d7c9586d482d866e882a25f788e269683c38fb96ec09bcdd67e5` |
| 原生补证执行脚本 | `dd0d37ec293efc83b700f0b53fd0f0155159f9be2c2589481197c369db379289` |
| 原生补证结果 | `91b638b2bca6346842047e483612ed43a362ac1f19dd57f811939825b6386d0a` |
| 五真实 AC6 汇总 | `dc2e24f3328254a7d0dd9751d657b73f2c8dec710e105bfccccb1d318e531d35` |
| 同路径及输入等价核对 | `fb49b772528f17094937f675adc5dbf614d77afc0d5038805ff7d23ab5817ff7` |
| IDE 元数据并行差异核对 | `eb0464182f3ae504e0c0c1e9b9713fd3dc4befef3e7bb5c3af5433eb0ef03752` |
| 最终七件冻结输入指纹 | `8a5c27c59653f8b97ba4d8221bb6618607b6aa954a683fc3b4329efe8ee08d75` |
| 最终独立完整 Host 实际执行记录 | `4dc870254d2dc373fa1bd1c9704edc3b37fe2872ec28ed4b3c9de40c1ea90d09` |
| 最终独立验证汇总 | `191ace6a5b413fb722e26bfaefe11a747d122ecf25b67030ea598cb86481567d` |

## 附录 C｜现场真实目标镜像指纹

| 目标 | HEX SHA-256 | MAP SHA-256 |
|---|---|---|
| CVM0146 EVB | `6840604a06ea4196e12432f1e6b5dd3e01b17c0986d71f08960acc112002f7a9` | `3ff8b98030949cf8b82332fefeec322458d07d82cfee33056bf2ed9ac124292a` |
| TurnLamp | `edc64977f942e48567cb188658b441711acd7c42e473b63c60091baf8e8c4ee5` | `46d61c8ffa91c1c0ecff02d88b8a7efc092bcd8eeeb7e2f39836a58396aab0b8` |
| Demo 普通 | `bae932c19d401644b249cf5a0c4dc0d5e73d89a4495722466083b0bad82ad678` | `fc07068b826501e398a3134e796cc13dcd8144bf3ae692e2d1e1dd9e811a5cbe` |
| Demo managed | `08da7c1becbdcab1a8cc5f7cac1ca29e5f627e9b81525a9a8079da029cf09689` | `9846df582b2fc0e091e7152106b419368489c41681a98cd44117b6621b97b192` |
| Demo cold probe | `9a57b07ecf56d0f83cb58e5d1f1ca756b579c95ef97be5cca86053ede3bba4d3` | `c0750e41cb306219f8ecd1aeaa5ed3987e45b2f23d8e064e07b39970a1918f02` |

## 附录 D｜洁净候选输入与证据指纹

| 类型 | 路径 | 洁净基线 SHA-256 | 洁净候选 SHA-256 |
|---|---|---|---|
| 生产 | `Makefile` | `b2bd152a51dc376b4f02f0d144e076704bb94e0f0d386e8361b5b158bb99348b` | `6e08418f899a61f049499682a5b09cc28a848ea0b518ed45b118883424790c82` |
| 生产 | `src/cpu/Kconfig` | `09b794cb3a2427d4fb4356fc0154780c5ca8d3a3874e1a48b3d6a78ce49cb038` | `588f220aee9e62769649fe5d92f111d6aa157fd7253ca0b38b1317e4cadea92c` |
| 生产 | `scripts/platform_config.py` | `6ec8d0b0e45e0d8f3ba416a9d2599ddf5f16cb0de43f04f98a85c19af121e666` | `9ee92b1ee27f5750cba2c33f38f5f0db1139ae1f5ad4925c6fd8c1549f0ca0c8` |
| 生产 | `scripts/prj.py` | `880af0a82bc280c7f5ca9b1ba8d447e6b5d1d92bfad4c5d4d57513e67685ee28` | `4e15fc9ce4472dd38cf2a087d38e2ff0756e5e433d270f96b74da2151939e795` |
| 生产 | `project/turn_lamp/refresh_keil.py` | `7ab34693a0e5089286d14ed459eb487015191e48fa76b46df0784ece15fc219d` | `c3e861a5dfbf19d67bb5c8623ff53a2954aa69a5608374b63f8d03f25f023eb4` |
| 生产 | `project/evb_body_demo/refresh_keil.py` | `f99564543d4dd6986030e28e55364e44427ed38e9b593d394f57c5419d4f8ae2` | `67bdd59eb91e274efe7e08f2e64ea0b90bb7cce78f3b558b2de218633d77c9d8` |
| 测试 | `scripts/tests/test_platform_build.py` | `b08a8fafefcd63809d77f370e1809e460bc10255fecb20011aa390e76e5acb85` | `c790454b4ce6608df288423b50d06fe0b2b64ced5bcc443f12d0226b9532fe5d` |

### 洁净候选实际证据（仅本地留存原始记录）

| 证据类型 | SHA-256 |
|---|---|
| 已公开 RST01 基线输入清单 | `509677221465889f781b74961d5e02c998650eb79ffac0c5f76fc0d37aba05ca` |
| 洁净候选七件差异清单 | `4bab38b62c037d0412679954c64bdd5df947c7e8f83a424589b705ad6f68aedc` |
| 洁净候选完整源清单 | `303d006ababcdb274c3f4f240564d502cb8e2c35b1db3b8e7e2f57f252c2a9ca` |
| 洁净候选独立验证汇总 | `e15fbdeee6dfafdee2e9f416311ed9ef24e8c2b12c49d86689e9a8e986ef9aad` |
| 五路真实原生生成与编译输入等价证明 | `c2f297f3f02e198bd0242dce822537ebfdbbe704a81ce6551828d00c7d5354d7` |
| 既有洁净 RST01 五实际 AC6 目标汇总 | `31547eb3d938c6303e6f59fd7f33344759a5bc0c33e16a588e66480ce9d4b21f` |
