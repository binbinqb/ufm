# UFM 嵌入式 C 编码与注释规范

**V0.5 · 正式采用 · 2026-12-23**。本规范用于 UFM 自有代码的编写和审查。目标是让第一次接触项目的人能从函数入口读到结果，能在调试器中停在每个重要判断上。本文代码片段用于说明接口契约与写法，不是新增的固件接口。

**适用范围**：UFM 自有手写 C、头文件和自有生成模板。优先级是功能和失败语义正确 → 运行资源和时序可说明 → 能读懂、能单步验证 → 统一格式。这里的“轻量”不是代码行数少，而是不为尚不存在的复用需求付出接口、常驻 RAM 和每轮运行成本。

## 当前样本：哪些应该保留，哪些应改

以下是对基线 `0ad5af0` 的抽查，用来说明规则，不是对整个仓库的符合性认证。

| 实际位置（仓库相对路径） | 审查时关注什么 |
|---|---|
| `src/tasks/cvm0146_evb/evb_load_requests.c:27–40` | 好例：先确认周期与点亮时长合法，再取模；关键条件都有单独断点。 |
| `src/mid/canif/canif.h:47–64` | 好例：区分 ISR 与前台所有权，把“发送已接管”限定为软件入队，没有许诺总线 ACK。 |
| `src/drivers/time_cm4.c:2–3,76` | 文件头误写成 `time_stm32l.c` 且 brief 为空；三目式还掩盖了“真实零”与“旧 deadline 的保留值”的差别。 |
| `src/drivers/adc/adc_cvm0146_common.c:126` | 把时钟范围判断与会配置硬件的 `dma_setup()` 放在同一短路式。应让校验和操作可分别跟踪，并保留失败语义。 |
| `project/turn_lamp/hsd_sim.c:46–59` | 虽无三目，GPIO 写返回值被丢弃后仍更新 `out->on`。在写注释前先分清请求、成功下发和实际灯态。 |

## 写一个函数

1. 函数名说明动作和对象。先写清何时调用、输入来自哪里、结果交给谁。简单函数直接用参数和返回值。
2. 在入口按顺序检查指针、初始化、范围和当前状态。遇到错误就给出明确结果，避免把正常流程放进多层判断。
3. 一步只做一件事。用 if 和 else，不使用三目运算符。不要在判断中赋值，避免长串短路表达式隐藏业务顺序。保留防止除零、越界或空指针访问的前置条件。
4. 先算出临时值，确认整组合法，再写入共享状态。状态更新完成后再通知上层。失败路径说明是否保留旧值、是否重试。
5. 中文注释解释原因、单位和边界。例如“重新开启接收后，跳过队列里之前收到的帧”。不要把每一行语句翻译一遍。

## 名称、接口和类型

- 沿用所在模块的公开前缀和命名风格。时间、比例和物理量在名字中体现单位。循环索引用 i 即可，通道、队首、实际帧和临时解包值用可辨认的名字。
- 布尔值用于是非判断。调用者需要区分忙、离线和非法参数时用具名结果。初始化能失败就要让调用者知道。沿用旧接口时写清成功值，特别检查 0 成功与 true 成功之间的适配。
- 模块公开头文件可独立包含。写清数据的写入者、允许的执行环境、指针有效期、重复调用和异常行为。内部函数优先文件私有，跨文件内部声明放私有头。
- 协议字段使用明确宽度，缩窄前查范围，浮点转换前查有限性。数组先查索引，时间差按约定使用无符号运算。不要依靠位域布局、强制对齐或强转掩盖错误。
- 只读输入使用 const。静态对象只保存跨周期信息。一次临时结果不默认创建全局对象。不要为了省一帧复制引入共享裸指针或删除中断同步。
- 不引入没有使用者的接口、宏层、管理器或兼容分支。删除旧入口前查源码、模板、脚本、测试、导出和外部接口要求。

### 变量命名与功能可读性

- **命名先回答“是什么、谁的、什么单位”。** 时间点用 `received_ms`，时间段用 `timeout_ms`；物理值用 `sense_mv` 或 `load_current_ma`；原始 ADC 码用 `adc_raw`。短循环用 `i` 没问题，跨多步处理不要用 `tmp1`、`data2`、`flag` 让人猜。
- 布尔值说清“什么为真”，如 `sample_valid`、`tx_pending`；不要用双重否定。请求值、写入结果和物理回读不是一件事：`load_requested_on` 和 `load_feedback_on` 不能混称 `load_state`。若调用者必须区分 OFFLINE、BUSY、INVALID，就用具名结果，不要压缩成成功/失败。
- 例如 `if (flag && write_output(v))` 把意图和副作用藏在一起，而且可能把“0 表示成功”读反。先按具名条件决定要不要写，再独立处理写操作的返回值；只在成功后更新已下发状态。不要为了避免两个判断就新建无职责包装函数。

**评审顺序**：先跟一遍正常、边界、失败三条路径，看数据所有者和更新点是否唯一、ISR 与前台交接是否完整、失败后旧值是否仍有效；再看命名和排版。协议编码或公开枚举不能为改名而改数值。资源优化要能解释节省了哪份常驻数据、增加了多少栈或时延，不以行数代替结论。

## 走读示例

电位器控制调光时，先判断是否选本地。选本地就检查采样和 0～1000‰ 范围，异常时返回产品规定的关闭值。正常时加 5 再除 10，得到四舍五入的百分比。只有没选本地时才检查远程有效性和范围。把这几步写成能分别下断点的判断，保留“本地采样失败不回退远程”的现有语义。

## 提交前自查

能否用一句话说明函数职责？失败后谁处理？同一字段是否有第二个写入者？边界前后各有一个测试吗？配置关闭后是否还引用被裁剪符号？静态 RAM 降低是否转嫁到栈？是否把计划误写成已验证？检查方法见 [验证手册](../06-开发与交付/testing.md)。

## 注释与 Doxygen

本规范从新文件和本次修改的接口开始执行，不表示历史文件已全部符合。**先让代码行为可信，再让注释准确，最后统一外观。** 英文为文件头、公开接口、类型和常量的默认语言；实现内部允许中文或中英结合，解释硬件时序、状态机、并发和失败边界。不必把同一句话翻译两次。C 文件和示例保持纯文本可读，不依赖图像插件。

### 文件头：写职责，不写简历

自有 `.h` 和 `.c` 都在顶部用 `/** ... */`；保留已有许可证和版权声明。文件名要与实际文件一致。`.h` 写“调用者可以依赖什么”，`.c` 写“本文件如何实现、谁拥有状态”；不要两处复制同一篇接口说明。下面是**完整模板**，尖括号是填写提示，不是可提交的信息。

```c
/**
 * @file    <actual_file_name.h>
 * @brief   <Public contract in one sentence.>
 * @details <Responsibility, ownership and what this module does not do.>
 *
 * @par File type
 * Public interface.
 * @par Status
 * <Draft / Experimental / Stable / Deprecated, as reviewed>.
 *
 * @author  <Verified author or responsible team>
 * @date    <Actual creation date, YYYY-MM-DD>
 * @version <Released or agreed interface version>
 * @par Revision history
 * <version> | <date> | <author> | <observable change>
 *
 * @note    <An assumption callers must preserve.>
 * @warning <A real failure mode and when it matters.>
 */
```

实现文件可以更短。例如下面是假设的产品文件，不是说 UFM 已有这一模块：

```c
/**
 * @file    current_sampling.c
 * @brief   Convert raw ADC codes to nominal shunt current.
 * @details The caller owns sampling and calibration; this file only converts units.
 * @par File type
 * Product implementation.
 * @warning An incorrect reference voltage scales every reported current.
 */
```

文件类型也可用 Private interface、Board configuration、Generated binding。生命周期与“工作区是否修改”不同；后者查 Git。新文件从第一天记录真实作者、日期；只有模块确实独立发版才填版本和简短修改记录。普通实现的变更留给 Git；历史资料不明时不补猜测值，不写空 `@brief`，不为每次保存升级版本。只有确有边界才用 `@note`、`@warning`，不要给每个文件套一段泛泛的警告。

### 复杂实现文件：在文件头后画出主要调用路径

接手者打开一个实现文件，应能回答三个问题：**从哪里进入？数据或状态交给谁？出了错，沿哪条路径查？** 跨 ISR 与前台、以状态机推进异步作业、或在多个入口之间共享队列和提交状态的自有 `.c`，紧接 Doxygen 文件头、在第一个 `#include` 前，用一个普通 `/* ... */` 回答这些问题。保留许可证和标准文件头；不要用第二个 `/**`，也不要将内部调用图放进公开头文件。单纯换算、薄封装、静态配置表不强制画图。自有生成物从模板改；第三方代码不补图。

- **先写边界。** 用一句话说模块负责什么、不解释什么；按需指出队列、索引或状态由谁写、谁读。
- **再写路径。** 用真实符号串起产品/调度入口、公开 API 和少数关键内部函数。标出初始化、ISR、前台周期、回调等上下文；写清“注册回调”和“执行回调”是两件事。用 `A -> B` 表示 A 直接调用 B；队列交接、状态转换、间接回调分别写明，不用箭头把先后执行误画成互调。
- **只留会影响判断的细节。** 例如：何时发布队列、何时允许更新索引、什么情况下保留旧值或上报失败。实现内部仍可在提交点旁解释时序或给出位图；函数头保留用途、输入、输出和结果，不再复制整张图。默认英文，遇到难点可用中文或中英混写，不做逐句翻译。

以 [CanIf 实现](../../src/mid/canif/canif.c) 和 [EVB 通信调度](../../src/tasks/cvm0146_evb/comm.c) 为例，下面只选收发主线；省略的旁路不表示不存在。

```c
/*
 * CanIf queues and routes raw CAN frames; it does not decode signals.
 *
 * Setup and product entry points
 *   [init] comm_init -> canif_init: registers receive for CAN_IOCTL_ISR_RX0.
 *   [main] comm_rx_run -> canif_status_run (only when elapsed_ms > 0).
 *          comm_rx_run -> canif_rx_run (every foreground pass).
 *          comm_tx_run -> canif_tx_run.
 *
 * RX: interrupt hands a frame to the foreground through the RX queue.
 *   [ISR callback] receive: stores frame and timestamp, then publishes head.
 *   [main] canif_rx_run -> dispatch: copies frame and timestamp, releases tail.
 *          dispatch -> select_route; on match, dispatch calls match->receive.
 *
 * TX: queue acceptance is not driver submission or proof of delivery.
 *   canif_send / canif_send_latest -> queue_tx.
 *   Latest only: queue_tx -> replace_periodic before the queue-full check.
 *   [main] canif_tx_run calls port->bus->send; CAN_SEND_BUSY keeps the head.
 */
```

评审时从图上任选一条正常路径和一条失败或交接路径，顺着符号对照实际代码；确认上下文、先后顺序、条件及结果没有说反。入口、队列发布点、回调归属或提交语义改变时，同次更新图。不列全部静态函数、源文件行号或随产品变化的参数表。

### 类型、常量和接口分别交代什么

| 对象 | 需要读者一眼知道 | 不需要 |
|---|---|---|
| 宏、标定量 | 单位、量程、来源；派生值从原始配置算出，必要时写公式及舍入规则 | 复制同一组标定数或把算出的近似值再硬编码一次 |
| 类型、枚举、状态机 | 表示什么、谁更新；只有序号在线上、存储或跨模块构成契约时明确数值及扩展规则 | 给纯内部无序枚举制造 ABI 约束 |
| 结构体、字段 | 用 `/**< ... */` 写单位、所有者、更新时间、无效语义；组合字段说明快照是否同轮 | 给直观字段逐行翻译 |
| 公开函数 | 声明旁默认只写 `@brief`（做什么）、`@param[in]` / `@param[out]`（单位、范围、失败时输出是否改变）；有返回值且语义不明显时选 `@return` 或 `@retval`。无参数、输出或返回值不写空项 | 不写函数作者、版本或修改历史；不为凑齐标签添加 `@details`、`@note`、`@see`，不在定义处重复一份 |
| 私有函数 | 名字与签名已说明职责时不强制写函数头；有难点就在函数体相应位置说明 | 给每个 getter 配模板，或把实现步骤写成函数头 |

接口确有“只允许前台调用”“指针只在本轮有效”等限制时，压缩为一条调用约束，放在模块说明、参数或返回说明中；不要让简短的函数头淹没这些真约束。文件级版本记录与函数无关。

```c
/** @brief Result recorded for each load in this example product.
 *  @note Values 0 and 1 are stored in this product's diagnostic record.
 *        Keep them stable; do not reuse a retired value.
 */
typedef enum {
    LOAD_DIAG_UNKNOWN = 0,
    LOAD_DIAG_VALID   = 1
} load_diag_state_t;

/** @brief Latest measurement published by the foreground sampler. */
typedef struct {
    uint16_t voltage_mv;  /**< Sense voltage in mV; meaningful only if valid. */
    uint32_t sampled_ms;  /**< Raw millisecond tick at acquisition; zero is valid. */
    bool valid;           /**< False before the first successful acquisition. */
} sense_sample_t;
```

**宏的注释放在哪里**：简单宏在定义的同一行末尾写 `/**< @brief ... */`，英文一句说清含义与单位；同组可适当对齐。`<` 表示注释属于前面的定义，值与注释之间至少留一个空格。需解释公式、假设、舍入或失效条件的宏，在 `#define` 前另起多行 Doxygen 注释；不要把说明塞进续行反斜杠后。见 [Doxygen：Putting documentation after members](https://www.doxygen.nl/manual/docblocks.html#memberdoc)。

### 示例：用注释与实现互相校验

以下是**单极性、零偏置、未校准**的教学示例，不是 EVB 电路标定值，也不是读 ADC 的驱动。假定用 12 位理想量化步长 Vref / 4096，而非用 4095 将两个端点拟合。产品更换参考源、分流电阻或增益时，只改板级事实来源；不要在驱动和产品各抄一份。双向采样须另建真实的零点、极性及标定契约。

```c
#include <stddef.h>
#include <stdint.h>

#define CURRENT_ADC_BITS       (12U)                      /**< @brief ADC resolution in bits. */
#define CURRENT_ADC_VREF_MV    (5000U)                    /**< @brief Nominal ADC reference voltage in mV. */
#define CURRENT_SHUNT_MOHM     (10U)                      /**< @brief Nominal shunt resistance in milliohms. */
#define CURRENT_AMP_GAIN       (20U)                      /**< @brief Nominal amplifier gain in V/V. */
#define CURRENT_ADC_LEVELS     (1UL << CURRENT_ADC_BITS)  /**< @brief Number of ADC levels, not the largest code. */

/**
 * @brief Nominal amperes per ADC count.
 * @details I_LSB[A] = Vref[mV] / (levels * R_shunt[mohm] * gain).
 *          For the parameters above, one count is about 6.1035 mA.
 */
#define CURRENT_LSB_A \
    ((float)CURRENT_ADC_VREF_MV / (float)CURRENT_ADC_LEVELS / \
     (float)CURRENT_SHUNT_MOHM / (float)CURRENT_AMP_GAIN)

/**
 * @brief Convert one ADC code to nominal non-negative current.
 * @param[in]  adc_raw   Unipolar ADC code, from 0 through levels - 1.
 * @param[out] current_a Current in amperes. Unchanged on failure.
 * @retval  0 Conversion completed.
 * @retval -1 Null output pointer or code outside the configured range.
 */
int CurrentSampling_Convert(uint16_t adc_raw, float *current_a)
{
    if (current_a == NULL) {
        return -1;
    }
    if (adc_raw >= CURRENT_ADC_LEVELS) {
        return -1;
    }

    *current_a = (float)adc_raw * CURRENT_LSB_A;
    return 0;
}
```

系数和公式只在派生宏处说明，函数头不重复。此例 `0 → 0 A`、`2048 → 12.5 A`；`4095` 合法，`4096` 非法且原输出不变。量程、位移宽度、除数和乘法中间值都要能由类型表示；若配置可变，配置入口须拒绝错位宽和零增益/阻值，不能寄希望于后面的类型转换。示例沿用用户给出的函数名，不要求为风格重命名已有公开 API。

### 实现内部怎么画清楚

图放在对应状态转换、ISR 交接或采样顺序附近，标出**触发条件和状态更新点**。图、枚举、超时和测试要用相同术语。下面只是示意，不代表已有产品的阈值或恢复策略：

```c
/*
 * IDLE -- enable --> SETTLING -- first fresh sample --> MONITORING
 * SETTLING   -- disable --> IDLE
 * MONITORING -- disable --> IDLE
 * SETTLING: 从输出使能后计时；使能前捕获的样本不能用于诊断。
 */
```

再看一个**示意的双字节 CAN 载荷**。这里只展示解包函数中容易读错的跨字节段落，不代表任何项目 DBC，也不涉及帧在总线上的物理发送位序。外层已经验证载荷长度至少为 2、输出指针有效。用一个固定字节向量同时检验图、掩码和解包结果：

```c
/*
 * Example payload layout; columns run from bit 7 (left) to bit 0.
 * byte[0]  [             raw[7:0]             ]
 * byte[1]  [ flags[3:0]      | raw[11:8]      ]
 *           bit 7 .... bit 4   bit 3 .... bit 0
 *
 * 例：BC 5A -> raw = 0xABC, flags = 0x5。
 * 第二字节必须先取低四位再左移；不能让 flags 混进 raw。
 */
uint16_t upper = (uint16_t)(payload[1] & 0x0FU);
*raw = (uint16_t)((upper << 8) | payload[0]);
*flags = (uint8_t)(payload[1] >> 4);
```

一张图只解答一个疑问。帧布局标清字节下标、位号、端序与界限；状态机标清进出条件；时序/并发标清写入者和发布点。公式、截断、失败回退只在实际执行它们的位置解释；普通赋值和一眼能懂的空指针检查不逐行加注释。

少写连续布尔判断，不等于把所有 `&&`、`||` 都拆开；同一组无副作用的范围校验可放一起，空指针保护必须先于解引用。参数无效、配置失败、业务拒绝是不同的原因；不要把这些判断和会写寄存器、启动 DMA、弹出队列的调用塞在同一条短路表达式里。提前返回前留意恢复中断、释放事务和保留旧状态。不要为了缩短行数把 `if` 换成三目，也不要为了“面向对象”增加没有独立职责的转发函数和设备注册表。

### 采用范围与评审门槛

1. 新写/修改的自有 C 和公开头文件按本规范走。沿用模块现有前缀和一致的缩进；同一改动不混多套风格。先修错文件名、错误单位、丢弃的失败返回和误导性注释，再改善排版。不要把全库重排混进功能提交。
2. 自有生成文件从输入或模板改，头部标明生成器及可追溯版本、输入来源、不要手改。固定输入应可重建；不加每次运行都变的时间戳。不手改原生 cantools 输出，不批量格式化第三方代码，保留原版权。CVM0146 SDK 及 reg 默认保持原厂版本；仅限缺陷明确且上层无法解决。先向用户说明缺陷、上层限制、改动文件与范围、风险、独立验证及回退方案，获明确同意才改（含用于测试的隔离副本）。一般任务或设计批准不适用；新增或扩大范围须重新同意。按[厂商补丁台账](../../src/cpu/cvm0146/SDK_PATCHES.md)登记授权日期、范围及依据，保留基线与验证证据。获准提交时每个厂商补丁单独提交，不混 UFM 适配或业务改动。
3. 对影响行为的改动，用 Host 覆盖上下界、空指针、失败后输出和恢复；影响寄存器/时序/保护的再做目标构建或隔离台架核对。文档改动至少对照代码名、单位、返回路径和图中状态。声称节约 Flash、RAM 或时延时，出示同配置 MAP 或测量；不能为了“变轻”移除队列发布、整帧校验或必要的临界区。
