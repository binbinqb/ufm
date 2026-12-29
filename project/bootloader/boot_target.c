/**
 * @file boot_target.c
 * @brief Boot qualification, SRAM command isolation and CVM0146 EVB handoff.
 * @details S2 at reset -> immutable maintenance permission. A write command never
 *          addresses Boot, DFlash or the tail outside the dedicated APP sectors.
 *          Bench-only FTFC calls run with original SDK object code in SRAM.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_target.h"
#include "evb_link.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include <string.h>

#define SLOT_END      (BOOT_META_BASE + BOOT_SECTOR_SIZE) /**< Exclusive. */
#define APP_STACK_TOP (0x2000F000UL) /**< This specific APP scatter contract. */
#define VECTOR_RAM    (0x1FFF0400UL) /**< Startup installs the 1 KiB SRAM table. */
#define RAM_CODE      __attribute__((section(".boot_ram"), noinline))

static bool strapped;
extern const gpio_t gpio_S2;

static bool contains(uint32_t address, uint32_t count)
{
    if (address < BOOT_APP_BASE || address >= SLOT_END) {
        return false;
    }
    return count != 0U && count <= SLOT_END - address;
}

bool boot_target_strap(void)
{
    if (gpio_cfg_h(GPIO_HANDLE(S2)) == 0) {
        /* Legacy GPIO read API takes a mutable pointer; its checked path only reads. */
        strapped = gpio_read_checked((gpio_t *)&gpio_S2) == 1;
    }
    return strapped;
}

bool boot_target_write_enabled(void)
{
#if UFM_EVB_FLASH_BENCH == 1
    return strapped;
#else
    return false;
#endif
}

static bool vectors_ok(void *ctx, uint32_t sp, uint32_t entry, uint32_t length)
{
    (void)ctx;
    if (sp != APP_STACK_TOP || (entry & 1U) == 0U) {
        return false;
    }
    if (length <= 0x400U || length > BOOT_APP_LIMIT - BOOT_APP_BASE) {
        return false;
    }
    uint32_t address = entry & ~1UL;
    return address >= BOOT_APP_BASE + 0x400U && address < BOOT_APP_BASE + length;
}

/* UFM_EVB_FLASH_BENCH is set only on the explicitly labelled engineering
 * target. Production-safe Boot cannot dispatch any erase or program command. */
#if UFM_EVB_FLASH_BENCH == 1
/* This symbol exists only when the scatter file actually places the vendor
 * object in the SRAM command region. Enabling only the C flag must not link. */
extern const uint8_t bench_ram_end[] __asm("Image$$BOOT_BENCH_LINK_MARK$$Base");
typedef enum { ERASE_SECTOR, PROGRAM_PHRASE, VERIFY_PHRASE } flash_op_t;

static RAM_CODE __attribute__((noreturn)) void flash_busy_trap(void)
{
    /* Never fetch a PFlash handler or force reset while CCIF is unconfirmed. */
    for (;;) {
        __NOP();
    }
}

static RAM_CODE bool ram_command(flash_op_t op, uint32_t address, uint8_t *data)
{
    uint32_t *dest = (uint32_t *)(uintptr_t)address;
    FlashDrvType *controller = &cvm_mcu.flashDrv;
    FlashDrv_Status result;
    if (op == ERASE_SECTOR) {
        result = FlashDrv_EraseSector(controller, dest, FLASHDRV_SCTERS_ONEPULSE);
        if (result != FLASHDRV_STATUS_SUCCESS) {
            return false;
        }
        result = FlashDrv_Read1sSection(controller, dest, BOOT_SECTOR_SIZE);
    } else if (op == PROGRAM_PHRASE) {
        result = FlashDrv_ProgramPhrase(controller, dest, data, true);
        if (result != FLASHDRV_STATUS_SUCCESS) {
            return false;
        }
        result = FlashDrv_CheckPhrase(controller, dest, data);
    } else {
        result = FlashDrv_CheckPhrase(controller, dest, data);
    }
    return result == FLASHDRV_STATUS_SUCCESS;
}

static bool guarded_command(flash_op_t op, uint32_t address, uint8_t *data)
{
    volatile uint32_t *vectors = (volatile uint32_t *)VECTOR_RAM;
    const uintptr_t ram_end = (uintptr_t)bench_ram_end;
    if (ram_end <= 0x1FFF0800UL || ram_end > 0x20000000UL) {
        return false;
    }
    if (!strapped || SCB->VTOR != VECTOR_RAM || !evb_media_ready()) {
        return false;
    }
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    const uint32_t nmi = vectors[2];
    const uint32_t fault = vectors[3];
    vectors[2] = (uint32_t)(uintptr_t)&flash_busy_trap;
    vectors[3] = (uint32_t)(uintptr_t)&flash_busy_trap;
    __DSB();
    __ISB();
    const bool ok = ram_command(op, address, data);
    vectors[2] = nmi;
    vectors[3] = fault;
    __DSB();
    __ISB();
    __set_PRIMASK(mask);
    return ok;
}
#endif

static bool read_stored(void *ctx, uint32_t address, uint8_t *out, uint32_t count)
{
    (void)ctx;
    if (out == NULL || !contains(address, count)) {
        return false;
    }
    /* Core requests aligned whole phrases, including metadata. Enforce this
     * at the edge rather than comparing an unspecified partial phrase. */
    if (((address | count) & (BOOT_PHRASE_SIZE - 1U)) != 0U) {
        return false;
    }
    for (uint32_t offset = 0; offset < count; offset += BOOT_PHRASE_SIZE) {
        const volatile uint8_t *source = (const volatile uint8_t *)(uintptr_t)(address + offset);
        for (unsigned i = 0; i < BOOT_PHRASE_SIZE; ++i) {
            out[offset + i] = source[i];
        }
        /* Do not clear inherited fault evidence. Reject a corrected or uncorrectable
         * AHB read. A synchronous CPU fault can still require reset with S2 held. */
        if (FtfcReg_GetFstatAhbDedF(cvm_mcu.flashDrv.reg) != 0U ||
            FtfcReg_GetFstatAhbSecF(cvm_mcu.flashDrv.reg) != 0U) {
            return false;
        }
#if UFM_EVB_FLASH_BENCH == 1
        /* A cached CPU value alone cannot attest programmed Flash. Compare
         * the physically stored phrase with that same SRAM copy via FTFC. */
        if (strapped && !guarded_command(VERIFY_PHRASE, address + offset, out + offset)) {
            return false;
        }
#endif
    }
    return true;
}

static bool erase_sector(void *ctx, uint32_t address)
{
    (void)ctx;
    if (!contains(address, BOOT_SECTOR_SIZE) || address % BOOT_SECTOR_SIZE != 0U) {
        return false;
    }
#if UFM_EVB_FLASH_BENCH == 1
    return guarded_command(ERASE_SECTOR, address, NULL);
#else
    return false;
#endif
}

static bool write_phrase(void *ctx, uint32_t address, const uint8_t *src)
{
    (void)ctx;
    if (src == NULL || !contains(address, BOOT_PHRASE_SIZE)) {
        return false;
    }
    if (address % BOOT_PHRASE_SIZE != 0U) {
        return false;
    }
#if UFM_EVB_FLASH_BENCH == 1
    uint8_t words[BOOT_PHRASE_SIZE];
    memcpy(words, src, sizeof(words));
    return guarded_command(PROGRAM_PHRASE, address, words);
#else
    return false;
#endif
}

const boot_flash_t boot_target_flash = {
    .read = read_stored, .erase_sector = erase_sector, .write_phrase = write_phrase,
    .vectors_valid = vectors_ok
};

/* ARM AAPCS: SP in r0, Thumb Reset_Handler in r1. No prologue, C calls,
 * stack access or return after the MSP changes. */
__attribute__((naked, noreturn)) static void enter_reset(uint32_t sp, uint32_t reset)
{
    __asm volatile ("msr msp, r0\n"
                    "dsb\n"
                    "isb\n"
                    "bx r1\n");
}

void boot_target_jump(uint32_t length)
{
    const uint32_t *vectors = (const uint32_t *)(uintptr_t)BOOT_APP_BASE;
    uint32_t sp = vectors[0];
    uint32_t reset = vectors[1];
    if (!vectors_ok(NULL, sp, reset, length) || __get_IPSR() != 0U) {
        return;
    }
    /* Before this point Boot has not configured CAN, SysTick or started WDG.
     * Mcu_Init bound SDK handles; only S2 has been explicitly configured.
     * APP startup clears ECC SRAM, relocates vectors and inherits the PLL. */
    __disable_irq();
    SysTick->CTRL = 0U;
    SysTick->LOAD = 0U;
    SysTick->VAL = 0U;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
    const uint32_t groups = (SCnSCB->ICTR & 0xFU) + 1U;
    for (uint32_t group = 0U; group < groups; ++group) {
        NVIC->ICER[group] = 0xFFFFFFFFU;
        NVIC->ICPR[group] = 0xFFFFFFFFU;
    }
    __set_BASEPRI(0U);
    __set_CONTROL(0U);
    SCB->VTOR = BOOT_APP_BASE;
    __DSB();
    __ISB();
    enter_reset(sp, reset);
}
