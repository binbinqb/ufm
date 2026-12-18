/**
 *  hvt.c
 *  common routine for irc boards and slot cards
 *  2021-07-04 miaofng initial version
 *  2023-02-05 miaofng copied from irt project
 */

#include "ulp/sys.h"
#include "hvt.h"
#include <string.h>
#include "common/bitops.h"
#include "common/ulib.h"

const hvt_mode_info_t hvt_mode_info_list[] = {
	{.has_lv = 1, .has_hv = 1, .ehv2h=1, .probe = 0, .btrig = 0}, /*HVW*/
	{.has_lv = 1, .has_hv = 1, .ehv2h=1, .probe = 0, .btrig = 0}, /*HVR*/
	{.has_lv = 1, .has_hv = 1, .ehv2h=0, .probe = 0, .btrig = 0}, /*IRT*/
	{.has_lv = 1, .has_hv = 0, .ehv2h=0, .probe = 0, .btrig = 1}, /*L2T*/
	{.has_lv = 1, .has_hv = 0, .ehv2h=0, .probe = 0, .btrig = 0}, /*CAN*/

	{.has_lv = 0, .has_hv = 1, .ehv2h=0, .probe = 0, .btrig = 0}, /*VHV*/
	{.has_lv = 1, .has_hv = 0, .ehv2h=0, .probe = 0, .btrig = 0}, /*VLV*/
	{.has_lv = 0, .has_hv = 0, .ehv2h=1, .probe = 1, .btrig = 1}, /*RMX*/
	{.has_lv = 0, .has_hv = 0, .ehv2h=1, .probe = 1, .btrig = 0}, /*RPB*/
	{.has_lv = 0, .has_hv = 0, .ehv2h=0, .probe = 0, .btrig = 0}, /*OFF*/
};

//to be use by sys.c when sys_emsg is NULL
const sys_emsg_t sys_emsg_list[] = {
	{HVT_E_SLOT,           "SLOT"},
	{HVT_E_CAN,            "CAN"},
	{HVT_E_DMM,            "DMM"},
	{HVT_E_INSTR,          "INSTR"},
	{HVT_E_QST_FULL,       "QST_FULL"},

	//slot error detail
	{HVT_E_SLOT_PARA,      "SLOT_PARA"},
	{HVT_E_SLOT_LOST,      "SLOT_LOST"},
	{HVT_E_SLOT_INIT,      "SLOT_INIT"},
	{HVT_E_SLOT_MODE,      "SLOT_MODE"},
	{HVT_E_SLOT_EXEC,      "SLOT_EXEC"},

	//lv
	{HVT_E_LV,             "LV"},
	{HVT_E_LV_WHEN_IDLE,   "LV_IDLE"},
	{HVT_E_LV_VCFG,        "LV_VCFG"},
	{HVT_E_LV_ICFG,        "LV_ICFG"},
	{HVT_E_LV_PROTECT,     "LV_PROTECT"},

	//end of list
	{HVT_E_OK,             "OK"},
};

hvt_mode_t hvt_mode;
static const char *const hvt_mode_name_list[] = HVT_MODE_NAMES;
const char *hvt_mode_print(hvt_mode_t mode)
{
	const char *name = "???";
	sys_verify(HVT_MODE_IS_VALID(mode));
	name = hvt_mode_name_list[mode];
error:
	return name;
}

hvt_mode_t hvt_mode_translate(const char *name)
{
	hvt_mode_t mode = HVT_MODE_INVALID;
	int idx = in_list_str(name, hvt_mode_name_list, HVT_NR_OF_MODE);
	sys_verify(idx >= 0);
	mode = (hvt_mode_t) idx;
error:
	return mode;
}
