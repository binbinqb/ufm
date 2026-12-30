/**
 * @file board_bsp.c
 * @brief Restore APP board resources after the matching Boot handoff.
 * @details Inherited clock -> Cache/prefetch -> media readiness -> time/WDG/CAN.
 * @author binbina <qingbinjia@qq.com>
 */
#include "board_bsp.h"
#include "evb_link.h"
#include "ulp/sys.h"
#include "ulp/wdg.h"

bool board_bsp_init(IsoTp_Params *params)
{
    Mcu_Init(&cvm_mcu);
    /* 继承 Boot 的时钟，恢复 Cache 和 PFlash 预取后再开放应用通信。 */
    CACHE->CTRL = 0x1C7U;
    SimReg_SetFlashPFlsPfbEn(SIM, 1U);
    __DSB();
    __ISB();
    if (CacheReg_GetCtrlEn(CACHE) == 0U || CacheReg_GetCtrlPfbEn(CACHE) == 0U) {
        return false;
    }
    if (SimReg_GetFlashPFlsPfbEn(SIM) == 0U || !evb_media_ready()) {
        return false;
    }
    time_init();
    if (!wdg_init() || !evb_link_open(params)) {
        return false;
    }
    return true;
}
