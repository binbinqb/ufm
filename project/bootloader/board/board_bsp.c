/**
 * @file board_bsp.c
 * @brief Prepare Boot board resources without changing update admission policy.
 * @details MCU initialization -> consume request -> sample S2 -> disable
 *          Cache/prefetch -> assess media. Product selects APP or Boot.
 * @author binbina <qingbinjia@qq.com>
 */
#include "board_bsp.h"
#include "boot_target.h"
#include "board_can.h"
#include "ulp/sys.h"

bool board_media_ready(void)
{
    /* Same non-clearing startup admission as sys_cvm0146.c. The public
     * Flash driver has no load-status API; use the named read-only SDK accessors. */
    if (FtfcReg_GetFstatFlDone(cvm_mcu.flashDrv.reg) == 0U) {
        return false;
    }
    if (FtfcReg_GetFstatFlErrF(cvm_mcu.flashDrv.reg) != 0U) {
        return false;
    }
    return FtfcReg_GetFstatCcif(cvm_mcu.flashDrv.reg) != 0U;
}

bool board_bsp_prepare(bool *app_request, bool *maintenance_strap)
{
    Mcu_Init(&cvm_mcu);
    *app_request = boot_target_take_request();
    *maintenance_strap = boot_target_strap();
    /* A physically requested recovery must stay accessible even if reading a
     * damaged image would fault. Never advertise an unverified old image. */
    /* 先锁存 S2，再关闭两条预取路径。配置异常时只提供诊断。 */
    CACHE->CTRL = 0U;
    SimReg_SetFlashPFlsPfbEn(SIM, 0U);
    __DSB();
    __ISB();
    bool media_ready = board_media_ready();
    if (CacheReg_GetCtrlEn(CACHE) != 0U || CacheReg_GetCtrlPfbEn(CACHE) != 0U) {
        media_ready = false;
    }
    if (SimReg_GetFlashPFlsPfbEn(SIM) != 0U) {
        media_ready = false;
    }
    return media_ready;
}
