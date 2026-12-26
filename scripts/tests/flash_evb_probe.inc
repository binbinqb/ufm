
/**
 * @file flash_evb_probe.inc
 * @brief 隔离 EVB 只读检查。关闭 NVM 后追加到产品配置文件。
 */
#if CONFIG_LIB_SHELL == 1 && CONFIG_DRIVER_FLASH == 1 && CONFIG_FLASH_NVM != 1
#include "ulp/flash.h"
#include "shell/cmd.h"

static int flash_evb_probe(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    const uintptr_t start = CVM_DFLASH_BASE + 64U * FLASH_PAGE_SZ;
    const flash_region_t region = {start, 2U * FLASH_PAGE_SZ};
    flash_blank_t blank = FLASH_NONBLANK;

    flash_result_t outside = flash_probe(&region, start + region.bytes, 8, &blank);
    flash_result_t unaligned = flash_probe(&region, start + 1U, 8, &blank);
    printf("outside=%d unaligned=%d preserved=%d\n", outside, unaligned, blank);

    /* 只判空，不打印介质内容，不提交任何写擦请求。 */
    flash_result_t status = flash_probe(&region, start + FLASH_PAGE_SZ - 8U, 16, &blank);
    printf("cross=%d\n", status);
    if (status == FLASH_OK) {
        printf("blank=%d\n", blank == FLASH_BLANK);
    }
    return 0;
}

DECLARE_CMD(cmd_flash_probe) = {"FPROBE", flash_evb_probe, "read-only DFlash probe"};
#endif
