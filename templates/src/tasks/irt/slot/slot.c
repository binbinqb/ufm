/**
 *  irc_iq.c
 *  for new irc board core mcu
 *  2021-06-24 miaofng initial version
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include "ulp/nvm.h"
#include <string.h>
#include "common/bitops.h"
#include "common/circbuf.h"
#include "ulp/can.h"
#include "slot.h"
#include "intrinsics.h"

static circbuf_t slot_instr_q;
irt_instr_t slot_instr_last; //keeps last instr

#if SLOT_EXEC_IN_ISR == 1
#define _dbg(x) if(0) {x;}
#else
#define _dbg(x) if(1) {x;}
#endif

#if SLOT_EXEC_IN_ISR == 1
	//run it asap, no instrq is needed
#else
void slot_instrq_flush(void)
{
	buf_flush(&slot_instr_q);
}

int slot_instrq_add(const void *instr)
{
	int ecode = -1;
	if(buf_left(&slot_instr_q) > sizeof(irt_instr_t)) {
		buf_push(&slot_instr_q, instr, sizeof(irt_instr_t));
		ecode = 0;
	}
	return ecode;
}
#endif

/**
 * 关闭指定总线上的插槽。
 * 
 * 本函数用于关闭指定总线上的一个插槽。它首先计算出相对于当前插槽编号的行号，然后检查该行号是否有效。
 * 如果有效，则打印调试信息并切换到指定的插槽。
 * 
 * @param bus 总线编号，用于指定要操作的总线。
 * @param line 插槽的行号，用于指定要操作的插槽。
 */
static void slot_close(int bus, int line)
{
    // 计算相对于当前插槽的行号
    int line_rel = line - slot_nr * SLOT_ROWS;
    
    // 检查行号是否有效
    if(SLOT_LINE_IS_VALID(line_rel)) {
        // 打印调试信息
        _dbg(
            printf("%c%d\n",
                irt_bus_names[bus], // 总线名称
                CMD_SHIFT(line)     // 转换后的命令行号
            );
        )
        
        // 切换到指定的插槽
        slot_bsp_switch(bus, line_rel, 1);
    }
}

/**
 * 关闭指定指令所涉及的插槽线路
 * 
 * @param instr 指向具体的指令结构体的指针，该结构体包含了关闭插槽线路所需的详细信息。
 * @return 总是返回0，表示函数执行完成。
 */
static int slot_close_lines(const irt_instr_t *instr)
{
	int bus = IRT_INSTR_BUS(instr); // 获取指令中指定的总线编号
	int from = instr->op2.from; // 获取指令中指定的起始行号
	int tail = instr->op2.tail; // 获取指令中指定的结束行号

#if 0
	// 下面的代码块被注释，是一种关闭线路的旧方法
	from -= slot_nr * SLOT_ROWS;
	tail -= slot_nr * SLOT_COLS;
	from = (from < 0) ? 0 : from;
	tail = (tail < SLOT_ROWS) ? tail : SLOT_ROWS;
	for(int line = from; line < tail; line ++) {
		slot_bsp_switch(bus, line, 1);
	}
#else
	// 使用新的方法关闭线路
	for(int line = from; line < tail; line ++) {
		slot_close(bus, line);
	}
#endif
	return 0;
}

/**
 * 关闭指定指令中mx单元的行
 * 
 * 该函数遍历指定指令中mx单元操作的起始行到结束行的所有列，并对每列的线进行关闭操作。
 * 
 * @param instr 指向包含要操作的mx单元起始行、结束行和总线信息的指令结构体的指针。
 * @return 函数执行成功返回0，否则返回-1。
 */
static int slot_close_mx_rows(const irt_instr_t *instr)
{
	int ecode = -1; // 初始化错误码为-1
	int bus = IRT_INSTR_BUS(instr); // 获取指令中的总线编号
	int row_from = instr->op2.from; // 获取指令中mx单元操作的起始行
	int row_tail = instr->op2.tail; // 获取指令中mx单元操作的结束行
	sys_verify(irm_matrix != NULL); // 确保矩阵irm_matrix不为空
	//sys_verify(irm_matrix->size == irm_matrix->fill); // 确保矩阵大小与填充数一致，注释掉的代码为调试时使用
	sys_verify(row_tail <= irm_matrix->nrow); // 确保操作的行数不超过矩阵的总行数

	// 遍历指定范围内的行
	for(int row = row_from; row < row_tail; row ++) {
		// 遍历当前行的所有列
		for(int col = 0; col < irm_matrix->ncol; col ++) {
			int line = irm_matrix->data[row * irm_matrix->ncol + col]; // 获取当前单元格的线号
			slot_close(bus, line); // 对当前线进行关闭操作
		}
	}

	ecode = 0; // 执行成功，修改错误码为0
error:
	return ecode; // 返回错误码
}

/**
 * 关闭指定指令中定义的列范围内的插槽
 * 
 * @param instr 指向包含要处理的列范围信息的指令结构体的指针。
 * @return 函数执行成功返回0，失败返回-1。
 */
static int slot_close_mx_cols(const irt_instr_t *instr)
{
	int ecode = -1; // 初始化错误码为-1
	int bus = IRT_INSTR_BUS(instr); // 获取指令中指定的总线编号
	int col_from = instr->op2.from; // 获取指令中指定的列起始位置
	int col_tail = instr->op2.tail; // 获取指令中指定的列结束位置
	sys_verify(irm_matrix != NULL); // 确保矩阵irm_matrix不为NULL
	//sys_verify(irm_matrix->size == irm_matrix->fill); // 确保矩阵大小与填充大小一致（当前注释掉）
	sys_verify(col_tail <= irm_matrix->ncol); // 确保列尾位置不超过矩阵的列数

	// 遍历指定范围内的每一列，然后遍历该列的每一行，关闭对应的插槽
	for(int col = col_from; col < col_tail; col ++) {
		for(int row = 0; row < irm_matrix->nrow; row ++) {
			int line = irm_matrix->data[row * irm_matrix->ncol + col]; // 获取当前单元格的值
			slot_close(bus, line); // 关闭指定总线上的插槽
		}
	}

	ecode = 0; // 执行成功，更新错误码为0
error:
	return ecode; // 返回错误码
}

/**
 * 关闭指定指令中定义的插槽区间
 * 
 * 该函数针对一个指令，关闭其指定的从某个起始索引到尾索引的插槽区间。它遍历这个区间内的每一行，
 * 并对每一行执行关闭操作。函数首先验证必要的矩阵结构是否已初始化且状态正确，然后执行关闭操作。
 * 
 * @param instr 指向包含要处理的插槽信息的指令结构体的指针。
 * @return 函数执行成功返回0，否则返回-1。
 */
static int slot_close_mx_vals(const irt_instr_t *instr)
{
	int ecode = -1; // 初始化错误码为-1
	int bus = IRT_INSTR_BUS(instr); // 获取指令中指定的总线编号
	int idx_from = instr->op2.from; // 获取插槽的起始索引
	int idx_tail = instr->op2.tail; // 获取插槽的尾索引，即结束位置
	sys_verify(irm_matrix != NULL); // 确保矩阵结构体已初始化
	//sys_verify(irm_matrix->size == irm_matrix->fill); // 确保矩阵已填充至预期大小，当前注释掉
	sys_verify(idx_tail <= irm_matrix->ncol * irm_matrix->nrow); // 确保索引范围在矩阵有效范围内

	// 遍历插槽区间内的每一行，执行关闭操作
	for(int idx = idx_from; idx < idx_tail; idx ++) {
		int line = irm_matrix->data[idx]; // 获取当前行号
		slot_close(bus, line); // 关闭指定总线上的行
	}

	ecode = 0; // 执行成功，更新错误码为0
error:
	return ecode; // 返回错误码
}

/**
 * 关闭指定行中某个范围内的插槽
 * 
 * 该函数针对一个指令，关闭指定行中从某个列开始到另一个列结束范围内的所有插槽。
 * 这里的关闭操作假定为对一个名为slot_close的函数的调用，该函数接受一个总线标识和
 * 一个线（slot）标识作为参数。
 * 
 * @param instr 指令结构体指针，包含需要操作的行、起始列、结束列等信息。
 * @return 返回执行状态码。成功时返回0，失败时返回-1。
 */
static int slot_close_mx_vals_of_row(const irt_instr_t *instr)
{
	int ecode = -1; // 初始化错误码为-1
	int bus = IRT_INSTR_BUS(instr); // 获取指令中的总线标识
	int col_from = instr->op3.from; // 获取指令中的起始列
	int col_tail = instr->op3.tail; // 获取指令中的结束列
	sys_verify(irm_matrix != NULL); // 确保矩阵不为空
	//sys_verify(irm_matrix->size == irm_matrix->fill); // 确保矩阵的大小与填充度一致（注释掉了，可能是待实现或调试中）
	sys_verify(col_tail <= irm_matrix->ncol); // 确保结束列不超过矩阵的列数

	// 遍历指定范围内的列，关闭对应的插槽
	for(int col = col_from; col < col_tail; col ++) {
		int line = irm_matrix->data[instr->op3.row_or_col * irm_matrix->ncol + col];
		slot_close(bus, line); // 调用函数关闭插槽
	}

	ecode = 0; // 执行成功，更新错误码为0
error:
	return ecode; // 返回执行状态码
}

/**
 * 关闭指定列的插槽
 * 
 * 该函数遍历指定列中的插槽，并尝试关闭它们。这涉及到对一个矩阵的操作，
 * 其中指令指定了要操作的列和起始及结束行。
 * 
 * @param instr 指向包含操作指令的结构体的指针。该结构体包括要操作的列的信息（列号），
 *              以及操作的起始行和结束行。
 * @return 函数成功执行时返回0，否则返回-1。
 */
static int slot_close_mx_vals_of_col(const irt_instr_t *instr)
{
	int ecode = -1; // 初始化错误码为-1
	int bus = IRT_INSTR_BUS(instr); // 获取指令中指定的总线编号
	int row_from = instr->op3.from; // 获取操作起始行
	int row_tail = instr->op3.tail; // 获取操作结束行
	sys_verify(irm_matrix != NULL); // 确保矩阵不为空
	//sys_verify(irm_matrix->size == irm_matrix->fill); // 确保矩阵的大小与填充相等（注释掉了，可能是待实现或调试中）
	sys_verify(row_tail <= irm_matrix->nrow); // 确保操作的结束行不超过矩阵的总行数

	// 遍历指定范围内的行，关闭对应列的插槽
	for(int row = row_from; row < row_tail; row ++) {
		int line = irm_matrix->data[row * irm_matrix->ncol + instr->op3.row_or_col];
		slot_close(bus, line); // 尝试关闭指定总线上的插槽
	}

	ecode = 0; // 成功执行，设置错误码为0
error:
	return ecode; // 返回错误码
}

/**
 * @brief 打开指定的槽位
 * 
 * 该函数根据传入的指令，打开对应的槽位。指令中的参数指定了要打开的总线，对于每个被指定的总线，
 * 函数会将该总线下的所有行切换为关闭状态。如果指令中的empt字段为0，表示此次操作是预期的操作，
 * 则会在函数结束时调用slot_bsp_wimg()函数。
 * 
 * @param instr 指令结构体，包含要打开的槽位的总线掩码和empt标志。
 * @return int 总是返回0。
 */
static int slot_open(const irt_instr_t *instr)
{
	int bus_mask = instr->para; // 获取指令中的总线掩码

	// 遍历所有总线，根据总线掩码打开指定的总线
	for(int bus = 0; bus < SLOT_COLS; bus ++) {
		if(bus_mask & (1 << bus)) { // 检查当前总线是否被指定打开
			_dbg(
				printf("X%c\n", irt_bus_names[bus]); // 打印调试信息，表示当前总线被打开
			)
			// 关闭当前总线下的所有行
			for(int line = 0; line < SLOT_ROWS; line ++) {
				slot_bsp_switch(bus, line, 0);
			}
		}
	}

	// 如果empt为1，调用slot_bsp_wimg()函数，这通常在函数结束时进行
	if(instr->empt) slot_bsp_wimg();
	return 0;
}

/**
 * @brief 根据指令切换插槽状态。
 * 
 * 该函数根据传入的指令信息，切换相应的插槽状态。如果指令标识为空指令，
 * 则会根据当前模式关闭对应的资源。指令非空时，会根据指令的目的地索引，
 * 执行对应的执行函数来完成插槽状态的切换。
 * 
 * @param instr 指向包含指令信息的结构体的指针。
 * @return int 返回执行状态码。成功时返回0，失败时返回-1。
 */
static int slot_switch(const irt_instr_t *instr)
{
	int ecode = -1; // 初始化返回码为-1，表示失败
	irt_instr_t instr_reset = {.code = IRT_CODE_X,.empt = 0}; // 定义一个重置指令
	slot_executor_t executor; // 定义执行器变量
	static slot_executor_t const executor_list[] = {
		slot_close_lines,
		slot_close_mx_rows,
		slot_close_mx_cols,
		slot_close_mx_vals,
		slot_close_mx_vals_of_row,
		slot_close_mx_vals_of_col,
	}; // 定义执行器列表，用于根据目的地索引选择执行函数

	// 处理空指令的情况
	if(instr->empt) {
		static const int diag_mode_list[] = {IRT_MODE_RPB, IRT_MODE_RMX, IRT_MODE_RX2}; // 定义诊断模式列表
		instr_reset.para = 1 << IRT_INSTR_BUS(instr); // 设置重置指令的参数
		// 检查当前模式是否为诊断模式，如果是，则将重置指令参数设置为15
		if(in_list_int(irt_mode, diag_mode_list, sizeof(diag_mode_list)/sizeof(diag_mode_list[0])) != NOT_IN_LIST) {
			instr_reset.para = 15;
		}
		// 验证插槽是否成功关闭
		sys_verify(!slot_open(&instr_reset));
	}

	// 验证目的地索引是否有效，并根据目的地执行相应的插槽状态切换函数
	sys_verify(instr->dest < IRT_NR_OF_DEST);
	executor = executor_list[instr->dest];
	sys_verify(!executor(instr)); // 执行插槽状态切换
	slot_bsp_wimg(); // 更新系统图像缓冲区
	ecode = 0; // 设置成功执行的返回码
error:
	return ecode; // 返回执行状态码
}

/**
 * 执行指令槽
 * 
 * 该函数负责根据传入的指令类型，找到对应的执行函数，并执行该函数。
 * 
 * @param instr 指向具体指令结构体的指针。
 * @return 执行成功返回0，失败返回-1。
 */
int slot_exec(irt_instr_t *instr)
{
	int ecode = -1; // 初始化返回码为-1，代表错误

	slot_executor_t executor; // 定义执行器函数指针

	// 静态数组，用于存储不同指令类型的执行函数指针
	static slot_executor_t const executor_list[]  = {
		slot_switch, // IRT_CODE_A
		slot_switch, // IRT_CODE_B
		slot_switch, // IRT_CODE_U
		slot_switch, // IRT_CODE_G
		slot_open,   // IRT_CODE_X
		NULL,        // IRT_CODE_W
		irm_new,     // IRT_CODE_MX_NEW
		irm_add,     // IRT_CODE_MX_ADD
		irm_sel,     // IRT_CODE_MX_SEL
	};

	// 调试代码：打印当前执行的指令
	_dbg(
		char str[32];
		irt_instr_print(str, instr);
		printf("slot_exec: %s\n", str);
	)

	// 验证指令代码是否在有效范围内
	sys_verify(instr->code < NR_OF_CODE);
	// 根据指令代码获取对应的执行函数
	executor = executor_list[instr->code];
	// 验证执行函数是否非空
	sys_verify(executor != NULL);
	// 执行指令，并验证执行结果
	sys_verify(!executor(instr));

	ecode = 0; // 执行成功，更新返回码为0
error:
	return ecode; // 返回执行结果
}

static void slot_init(void)
{
	irm_init();
#if SLOT_EXEC_IN_ISR == 1
#else
	buf_init(&slot_instr_q, sizeof(irt_instr_t) * SLOT_INSTR_QSZ);
#endif
}

#if SLOT_EXEC_IN_ISR == 1
#else
static int slot_update(void)
{
	/*do not excute cmds in case sys has error
	keep the error scene until 'mode' cmd*/
	int ecode = -1;
	while(!sys_ecode) {
		__disable_interrupt();
		int popped = buf_pop(&slot_instr_q, &slot_instr_last, sizeof(irt_instr_t));
		__enable_interrupt();
		if(!popped) break;
		sys_verify(!slot_exec(&slot_instr_last));
	}
	ecode = 0;

error:
	return ecode;
}
#endif

int main(void)
{
	sys_init();
	slot_bsp_init();
	slot_init();
	shell_mute(NULL);
	while(1) {
		sys_update();
		slot_bsp_update();
#if SLOT_EXEC_IN_ISR == 1
#else
		if(slot_update()) {
			slot_bsp_error(IRT_E_SLOT_EXEC);
		}
#endif
	}
}

#if SLOT_EXEC_IN_ISR == 1
#else
static int cmd_irt_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"irt exec +U5           exec the specified instr\n"
		"irt last               query the last excuted instr\n"
		"irt mode [W4R]         change slot card work mode\n"
	};

	if(argc == 1) {
		printf(usage);
		printf(irt_instr_help);
		printf("==================mode==================\n");
		for(int i = 0; i < IRT_NR_OF_MODE; i ++) {
			printf("IRT_MODE_%02d: %s\n", i, irt_mode_names[i]);
		}
		return 0;
	}

	enum {
		CMD_EXEC,
		CMD_LAST,
		CMD_MODE,
	};

	static const char *cmd_list[] = {
		"exec",
		"last",
		"mode",
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_EXEC:
		emsg = CMD_ERR_ESYS;
		sys_verify(!sys_ecode);
		emsg = CMD_ERR_PARA;
		sys_verify(argc == 3);
		{
			__disable_interrupt();
			int ecode = irt_parse_all_to_queue(&slot_instr_q, argv[2]);
			__enable_interrupt();
			sys_verify(!ecode);
		}
		break;
	case CMD_LAST:
		{
			char str[32] = "";
			irt_instr_print(str, &slot_instr_last);
			printf("<+%u, LAST_INSTR=0x%08X(%s)\n", slot_instr_last.code, slot_instr_last.word, str);
		}
		return 0;
	case CMD_MODE:
		if(argc > 2) {
			int mode;
			sys_verify(argc == 3);
			//sys_verify(sscanf(argv[2], "%d", &mode) == 1);
			mode = in_list_str(argv[2], irt_mode_names, IRT_NR_OF_MODE);
			sys_verify((mode >= 0) && (mode < IRT_NR_OF_MODE));
			slot_bsp_mode(mode);
			break;
		}
		printf("<%+d, IRT_MODE_%s\n", irt_mode, irt_mode_names[irt_mode]);
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_irt = {"irt", cmd_irt_func, "irt related cmds"};
DECLARE_SHELL_CMD(cmd_irt)
#endif
