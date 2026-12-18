/* irt.h common routine used by irc board & slot card
*	miaofng@2021-07-04 initial version
*	miaofng@2023-02-05 copied from irt project
*/
#ifndef __HVT_H__
#define __HVT_H__

#define IRT_SLOT_MAX  32
#define IRT_SLOT_ROWS 32
#define IRT_SLOT_COLS 4
#define IRT_LINE_MAX (IRT_SLOT_MAX * 32) //exclude

/*max nr of matrix supported*/
#define IRT_MX_LIST_SZ 4
#define IRT_MX_SIZE_MAX 100 //max 100*100

//cmd i/f start from 1, but internal data start from 0
#define IRT_SHIFT(pin) ((pin) - 1)
#define CMD_SHIFT(pin) ((pin) + 1)
#define CMD_LINE_IS_VALID(line) \
	(((line) > 0) && ((line) <= CMD_SHIFT(IRT_LINE_MAX)))
#define CMD_MXSZ_IS_VALID(row_or_col) \
	(((row_or_col) > 0) && ((row_or_col) < CMD_SHIFT(IRT_MX_SIZE_MAX)))

#include "hvt_can.h"
#define HVT_RLY_MS 5

enum {
	HVT_E_OK,

	HVT_E_SLOT,       //le sig is pulled down by some slot
	HVT_E_CAN,        //irc can send error
	HVT_E_DMM,        //dmm handshake error
	HVT_E_INSTR,      //instr run error
	HVT_E_QST_FULL,   //state output queue is full

	//slot error detail
	HVT_E_SLOT_PARA = 0x200,  //can msg para error - not used
	HVT_E_SLOT_FULL,  //can msg queue full error - not used
	HVT_E_SLOT_LOST,  //lost ping msg over HVT_LOST_MS
	HVT_E_SLOT_INIT,  //slot is in init status
	HVT_E_SLOT_MODE,  //not supported mode
	HVT_E_SLOT_EXEC,  //instr runtime error

	//lv
	HVT_E_LV = 0x300,
	HVT_E_LV_WHEN_IDLE,
	HVT_E_LV_VCFG,
	HVT_E_LV_ICFG,
	HVT_E_LV_PROTECT,
};

typedef enum {
	//0-DC5KV
	HVT_MODE_HVW,   //ehv=H, hvg=B,        lv=U/G
	HVT_MODE_HVR,   //ehv=H, hvg=B@dmm_i,  lv=U/G

	//0-DC1KV
	HVT_MODE_IRT,	//ehv=A/B, lv=U/G
	HVT_MODE_L2T,   //dmm=A/B, lv=U/G
	HVT_MODE_CAN,   //can=A/B, lv=U/G

	//DIAG
	HVT_MODE_VHV,	//dmm = hv = A/B
	HVT_MODE_VLV,	//dmm = lv = U/G
	HVT_MODE_RMX,	//probe = dmm meter
	HVT_MODE_RPB,	//probe = ohm meter

	HVT_MODE_OFF,   //could be used as ordinary 4x32 relay matrix

	HVT_NR_OF_MODE,
	HVT_MODE_INVALID,
} hvt_mode_t;

typedef struct {
	uint8_t has_lv : 1; //allow lv
	uint8_t has_hv : 1; //allow hipot(gpio IRT_EN)
	uint8_t ehv2h  : 1; //allow H bus = ehv
	uint8_t probe  : 1; //use probe+/-
	uint8_t btrig  : 1; //auto trig dmm when exec B instr
} hvt_mode_info_t;

extern const hvt_mode_info_t hvt_mode_info_list[];

#define HVT_MODE_NAMES { \
	"HVW", "HVR", "IRT", "L2T", "CAN", \
	"VHV", "VLV", "RMX", "RPB", "OFF"  \
}

#define HVT_MODE(mode) ((hvt_mode_t)(mode & 0x7F))
#define HVT_MODE_FLAG_ADD 0x80
#define HVT_MODE_IS_VALID(mode) (HVT_MODE(mode) < HVT_NR_OF_MODE)

extern hvt_mode_t hvt_mode;
const char *hvt_mode_print(hvt_mode_t mode);
hvt_mode_t hvt_mode_translate(const char *name);

#endif /*__HVT_H__*/
