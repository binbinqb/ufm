/* irt.h
*	miaofng@2021-07-04 initial version
*/
#ifndef __IRT_H_
#define __IRT_H_

#define IRT_SLOT_MAX  32
#define IRT_SLOT_ROWS 32
#define IRT_SLOT_COLS 4
#define IRT_LINE_MAX (IRT_SLOT_MAX * 32) //exclude
#define IRT_PING_MS  1000
#define IRT_LOST_MS  (IRT_PING_MS * 3 + 10)

#define IRT_RLY_MS 5
#define IRT_PSUP_MS  100 //power up
#define IRT_PSDN_MS  100 //power dn
#define IRT_VCMP_MS  1000 //max duration between vmcomp and trig pulse

/*max nr of matrix supported*/
#define IRT_MX_LIST_SZ 4
#define IRT_MX_SIZE_MAX 100 //max 100*100

//cmd i/f start from 1, but internal data start from 0
#define IRT_SHIFT(pin) ((pin) - 1)
#define CMD_SHIFT(pin) ((pin) + 1)
#define CMD_LINE_IS_VALID(line) \
	(((line) > 0) && ((line) < CMD_SHIFT(IRT_LINE_MAX)))
#define CMD_MXSZ_IS_VALID(row_or_col) \
	(((row_or_col) > 0) && ((row_or_col) < CMD_SHIFT(IRT_MX_SIZE_MAX)))

#define IRT_CAN_BAUD 500000
enum {
	//slot->irc
	CAN_ID_DUMP0 = 0x100,
	CAN_ID_DUMP1, //relay image@00..15
	CAN_ID_DUMP2, //relay image@16..31

	#define CAN_ID_SLOT(x) ((x) + 0x200)
	#define CAN_ID2SLOT(x) ((x) - 0x200)

	//irc->slot
	CAN_ID_PING = 0x400,    //data := slot_nr(range: 0-15)
	/* when slot card recv 'mode' cmd, it will:
	- switch work mode
	- clear system error history
	- empty instr queue
	*/
	CAN_ID_MODE,            //data := mode,
	/*relay related operations*/
	CAN_ID_EXEC,            //data := one or two instr_t
	/*slot debug*/
	CAN_ID_SDBG,
	CAN_ID_SRST, /*system reset*/
};

enum {
	IRT_E_OK,

	IRT_E_SLOT,       //le sig is pulled down by some slot
	IRT_E_CAN,        //irc can send error
	IRT_E_DMM,        //dmm handshake error
	IRT_E_INSTR,      //instr run error
	IRT_E_QST_FULL,   //state output queue is full
	IRT_E_HV_DN,

	//slot error detail
	IRT_E_SLOT_PARA = 0x200,  //can msg para error
	IRT_E_SLOT_FULL,  //can msg queue full error
	IRT_E_SLOT_LOST,  //lost ping msg over IRT_LOST_MS
	IRT_E_SLOT_INIT,  //slot is in init status
	IRT_E_SLOT_MODE,  //not supported mode
	IRT_E_SLOT_EXEC,  //instr runtime error

	//lv
	IRT_E_LV = 0x300,
	IRT_E_LV_WHEN_IDLE,
	IRT_E_LV_VCFG,
	IRT_E_LV_ICFG,
	IRT_E_LV_PROTECT,

	//is
	IRT_E_IS = 0x400,
	IRT_E_IS_WHEN_IDLE,
	IRT_E_IS_ICFG,
	IRT_E_IS_PROTECT,

	//hv
	IRT_E_HV = 0x500,
	IRT_E_HV_VCFG,
	IRT_E_HV_WHEN_IDLE,
	IRT_E_HV_PROTECT,
	IRT_E_VS,
	IRT_E_VS_WHEN_IDLE,
	IRT_E_VS_PROTECT,
};

typedef enum {
	IRT_MODE_ERR,   //mostly caused by hardware fault

	IRT_MODE_HVR,	//insulation resistance test
	IRT_MODE_L4R,   //=W4R, except current source is dmm supplied
	IRT_MODE_W4R,   //use Is
	IRT_MODE_L2T,   //normal 2line dmm measure V/R mode

	IRT_MODE_RPB,	//probe mode, also for zif cal, 4wire mode to measure res between line and probe
	IRT_MODE_RMX,	//matrix self test mode - 4line, for din cal
	IRT_MODE_RX2,	//matrix self test mode - 2line, for din cal

	IRT_MODE_VHV,	//hv calibration mode
	IRT_MODE_VLV,	//lv calibration mode
	IRT_MODE_IIS,	//is calibration mode

	IRC_MODE_IRT,	//external ir tester is used
	IRT_MODE_OFF,   //could be used as ordinary 4x32 relay matrix

	IRT_NR_OF_MODE,
} irt_mode_t;

#define IRT_MODE(mode) ((irt_mode_t)(mode & 0x7F))
#define IRT_MODE_FLAG_ADD 0x80

int irt_mode_has_lv(void);
int irt_mode_has_hv(void);
int irt_mode_has_is(void);
extern irt_mode_t irt_mode;
extern const char *const irt_mode_names[];
#define IRT_MODE_NAMES { \
	"ERR", \
	"HVR", "L4R", "W4R", "L2T", \
	"RPB", "RMX", "RX2", \
	"VHV", "VLV", "IIS", \
	"IRT", "OFF" \
}

/*note: bus is equal to code value*/
#define IRT_INSTR_BUS(instr) (instr->code)

//at most 16 opcodes
enum {
	IRT_CODE_A, /*bus 0*/
	IRT_CODE_B, /*bus 1*/
	IRT_CODE_U, /*bus 2*/
	IRT_CODE_G, /*bus 3*/
	IRT_CODE_X, //+none or mask
	IRT_CODE_W, //+mS

	IRT_CODE_MX_NEW,
	IRT_CODE_MX_ADD,
	IRT_CODE_MX_SEL,

	NR_OF_CODE,
	IRT_CODE_INVALID,
};

enum {
	IRT_DEST_LINE, //A1, B2-3, +U4, +G5 ..
	IRT_DEST_MX_ROW, //AR1, AR1-2
	IRT_DEST_MX_COL, //AC1, AC1-2
	IRT_DEST_MX_VAL, //AV1, AV1-2
	IRT_DEST_MX_VAL_OF_ROW, //AR1.2, AR1.2-3
	IRT_DEST_MX_VAL_OF_COL, //AC1.2, AC1.2-3
	IRT_NR_OF_DEST,
	IRT_INVALID_DEST,
};

extern const char *const irt_dest_names[];
#define IRT_DEST_NAMES {"", "R", "C", "V", "R", "C"}

extern const char *irt_code_names;
#define IRT_CODE_NAMES "ABUGXW"
extern const char * irt_bus_names;
#define IRT_BUS_NAMES "ABUG"
extern const char * irt_instr_help;

/*
 * irt_instr_t: 定义了一个指令结构体，用于表示不同类型的指令。
 * 这个结构体通过联合（union）的方式，支持多种不同类型的操作数和操作。
 * 其中包括单操作数指令、双操作数指令、三操作数指令，以及与矩阵操作相关的指令。
 */
typedef union {
    /* 单操作数指令结构体 */
    struct {
        uint32_t code : 4;    // 指令代码
        uint32_t empt : 1;   // 是否清空所有数据
        uint32_t dest : 3;    // 目标标识
        uint32_t para : 24;   // 参数
    };

    /* 双操作数指令结构体 */
    struct {
        uint32_t : 8;         // 保留位
        uint32_t from : 12;   // 起始行/列/索引号
        uint32_t tail : 12;   // 排除范围
    } op2;

    /* 三操作数指令结构体 */
    struct {
        uint32_t : 8;         // 保留位
        uint32_t row_or_col : 8;   // 行或列标识
        uint32_t from : 8;   // 起始索引号
        uint32_t tail : 8;   // 排除范围
    } op3;

    /* 用于创建或选择矩阵的指令结构体 */
    struct {
        uint32_t code: 4;     // 指令代码
        uint32_t : 4;         // 保留位
        uint32_t idx : 8;     // 索引号
        uint32_t row : 8;     // 行号
        uint32_t col : 8;     // 列号
    } mx_new;

    /* 选择矩阵并校验CRC的指令结构体 */
    struct {
        uint32_t code: 4;     // 指令代码
        uint32_t crcy: 1;     // CRC是否有效
        uint32_t : 3;         // 保留位
        uint32_t idx : 8;     // 索引号
        uint32_t crc : 16;    // CRC校验值
    } mx_sel;

    /* 向矩阵中添加元素的指令结构体 */
    struct {
        uint32_t code: 4;     // 指令代码
        uint32_t dual: 1;     // arg1是否有效
        uint32_t seq : 3;     // 序列标识
        uint32_t arg0: 12;    // 参数1
        uint32_t arg1: 12;    // 参数2
    } mx_add;

    uint32_t word;           // 整体32位字访问
} irt_instr_t;

//para for sdbg request
typedef struct {
	uint8_t dest; //0xff for all slots
	uint8_t ping_y : 1; //ping para is effective
	uint8_t ping   : 1; //enable or disable slot card ping detection
	uint8_t dump_y : 1; //request specified slot upload its image info
} irt_sdbg_t;

typedef struct {
	uint8_t slot; //0..15
	uint8_t sw_line;
	uint8_t sw_vbus;
} irt_dump_t;

//echo for ping request
typedef struct {
	uint8_t diag : 1; //slot card DET pin is pulled down
	uint8_t :7;
	uint8_t mode; //IRT_MODE_XXX
	int16_t ecode; //sys_ecode @ slotx
	irt_instr_t last;
} irt_echo_t;

#include "common/circbuf.h"
/*parse the first instructions from str to 32bit binary format*/
int irt_parse(irt_instr_t *result, const char *str);
int irt_parse_all_to_queue(circbuf_t *q, const char *str);
int irt_instr_print(char *str, const irt_instr_t *instr);
void irt_slot_dump(uint8_t sw_line, uint8_t sw_vbus, const void *image);

//irm
typedef struct {
	int16_t *data;
	uint8_t nrow;
	uint8_t ncol;
	uint16_t crc;

	uint16_t size; //=nrow * ncol
	uint16_t fill; //fill index
} irm_matrix_t;

extern irm_matrix_t *irm_matrix;
void irm_init(void);
int irm_new(const irt_instr_t *instr);
int irm_add(const irt_instr_t *instr);
int irm_sel(const irt_instr_t *instr);

#endif /*__IRT_H_*/
