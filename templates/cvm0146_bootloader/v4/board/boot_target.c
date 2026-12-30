/**
 * @file boot_target.c
 * @brief Boot qualification, SRAM command isolation and CVM0146 EVB handoff.
 * @details S2 at reset -> immutable maintenance permission. A write command never
 *          addresses Boot, DFlash or the tail outside the dedicated APP sectors.
 *          FTFC calls run with original SDK object code in SRAM.
 * @author binbina <qingbinjia@qq.com>
 */
#include "boot_target.h"
#include "boot_handoff.h"
#include "board_bsp.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include <string.h>

#define SLOT_END      (BOOT_META_BASE + BOOT_SECTOR_SIZE) /**< Exclusive. */
#define APP_STACK_TOP (0x2000F000UL) /**< This specific APP scatter contract. */
#define VECTOR_RAM    (0x1FFF0400UL) /**< Startup installs the 1 KiB SRAM table. */
#define RAM_CODE      __attribute__((section(".boot_ram"), noinline))

static bool strapped;
static bool app_requested;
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

bool boot_target_take_request(void)
{
    bool request = false;
    /* 调试器可在上电后先触发软件复位。首次初始化之前不能读 ECC RAM。 */
    const bool cold = ResetDrv_IsResetSticky(&cvm_mcu.resetDrv, RESETDRV_SOURCE_POR);
    if (!cold && ResetDrv_IsResetCaused(&cvm_mcu.resetDrv, RESETDRV_SOURCE_SYS) &&
        !ResetDrv_IsResetCaused(&cvm_mcu.resetDrv, RESETDRV_SOURCE_POR)) {
        request = boot_handoff_matches(BOOT_HANDOFF_REQUEST);
    }
    app_requested = request;
    boot_handoff_store(0U);
    __DSB();
    /* 只在写完两个字后消费 POR 粘滞位，其他复位历史保持不变。 */
    if (cold) {
        ResetDrv_ClrResetStickyFlag(&cvm_mcu.resetDrv, RESETDRV_SOURCE_POR);
    }
    return request;
}

bool boot_target_write_enabled(void)
{
    return strapped || app_requested;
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

/* 两个 Boot 目标都要先判空再读取，只有工程目标可擦写。 */
extern const uint8_t ram_end_marker[] __asm("Image$$BOOT_RAM_END$$Base");
#if BOOT_PROGRAM_SIZE != 256U || BOOT_SECTOR_SIZE != FLASHDRV_PFLASH_SECTOR_SIZE
#error "PFlash command geometry does not match the Boot layout"
#endif

#define FTFC_ERROR_FLAGS (FTFC_FSTAT_ACCERR_MASK | FTFC_FSTAT_PVIOL_MASK | \
                          FTFC_FSTAT_RDCOLERR_MASK | FTFC_FSTAT_RSPERR_MASK | \
                          FTFC_FSTAT_FL_ERRF_MASK | FTFC_FSTAT_FTFC_SECF_MASK | \
                          FTFC_FSTAT_FTFC_DEDF_MASK | FTFC_FSTAT_AHB_SECF_MASK | \
                          FTFC_FSTAT_AHB_DEDF_MASK)
#define FTFC_READY_FLAGS (FTFC_FSTAT_CCIF_MASK | FTFC_FSTAT_FL_DONE_MASK)
#define FLEXRAM_MODE_MASK (FTFC_FSTAT_RAMRDY_MASK | FTFC_FSTAT_EEERDY_MASK)

typedef enum {
    GUARD = 0, ERASE_SECTOR, ERASE_BLANK, PROGRAM_BLANK, PROGRAM_SECTION, PROBE_PHRASE,
    PREFLIGHT_PHRASE, VERIFY_PHRASE, AHB_READ
} flash_op_t;

typedef enum {
    COMMAND_FAILED = 0, COMMAND_OK, COMMAND_NONBLANK
} flash_result_t;

/* 记录最近一次命令的阶段和状态，异常时保留现场，不依赖固定 RAM 地址。
 * UINT32_MAX sdk_status means the current phase has not returned an SDK result.
 * Read before/after together: status flags alone cannot identify the phase. */
static volatile struct {
    uint32_t address;
    uint32_t phase;
    uint32_t before;
    uint32_t after;
    uint32_t sdk_status;
} boot_ftfc_evidence;

static RAM_CODE __attribute__((noreturn)) void flash_busy_trap(void)
{
    /* Never fetch a PFlash handler or force reset while CCIF is unconfirmed. */
    for (;;) {
        __NOP();
    }
}

/** @brief Start a passive record of one physical command. */
static RAM_CODE void observe_begin(flash_op_t op, uint32_t address, uint32_t status)
{
    boot_ftfc_evidence.address = address;
    boot_ftfc_evidence.phase = (uint32_t)op;
    boot_ftfc_evidence.before = status;
    boot_ftfc_evidence.after = status;
    boot_ftfc_evidence.sdk_status = UINT32_MAX;
}

/** @brief Check hardware admission/completion without clearing inherited flags. */
static RAM_CODE bool command_ready(const FtfcRegType *reg, uint32_t status)
{
    if ((status & FTFC_READY_FLAGS) != FTFC_READY_FLAGS) {
        return false;
    }
    if ((status & (FTFC_ERROR_FLAGS | FTFC_FSTAT_ERSA_REQ_MASK)) != 0U) {
        return false;
    }
    return FtfcReg_GetFcnfgErsSus(reg) == 0U && FtfcReg_GetFcnfgCcifIE(reg) == 0U;
}

/** @brief Classify command completion; only pure MGSTAT is a definite mismatch. */
static RAM_CODE flash_result_t observe_result(const FtfcRegType *reg, FlashDrv_Status result,
                                               bool permit_mismatch)
{
    const uint32_t status = reg->FSTAT;
    boot_ftfc_evidence.after = status;
    boot_ftfc_evidence.sdk_status = (uint32_t)result;
    if (!command_ready(reg, status)) {
        return COMMAND_FAILED;
    }
    if (result == FLASHDRV_STATUS_SUCCESS && (status & FTFC_FSTAT_MGSTAT0_MASK) == 0U) {
        return COMMAND_OK;
    }
    if (permit_mismatch && result == FLASHDRV_STATUS_ERROR &&
        (status & FTFC_FSTAT_MGSTAT0_MASK) != 0U) {
        return COMMAND_NONBLANK;
    }
    return COMMAND_FAILED;
}

/* Read the operation explicitly for each branch. AC6 otherwise folds this
 * selection into a computed TBB; keep the RAM closure directly auditable. */
static RAM_CODE flash_result_t ftfc_command(volatile flash_op_t op, uint32_t address, uint8_t *data)
{
    uint32_t *dest = (uint32_t *)(uintptr_t)address;
    FlashDrvType *controller = &cvm_mcu.flashDrv;
    FtfcRegType *reg = controller->reg;
    uint32_t status = reg->FSTAT;
    FlashDrv_Status result;
    observe_begin(op, address, status);
    if (!command_ready(reg, status)) {
        return COMMAND_FAILED;
    }

    if (op == ERASE_SECTOR) {
        result = FlashDrv_EraseSector(controller, dest, FLASHDRV_SCTERS_ONEPULSE);
        if (observe_result(reg, result, false) != COMMAND_OK) {
            return COMMAND_FAILED;
        }
        observe_begin(ERASE_BLANK, address, reg->FSTAT);
        result = FlashDrv_Read1sSection(controller, dest, BOOT_SECTOR_SIZE);
        return observe_result(reg, result, false);
    }
    if (op == PROGRAM_SECTION) {
        /* RM 32.3.5.7: PFlash programming requires 256-byte alignment.
         * The public SDK can switch EEPROM mode; prohibit that path before
         * its buffer copy, and verify ordinary FlexRAM mode again on return. */
        if ((status & FLEXRAM_MODE_MASK) != FTFC_FSTAT_RAMRDY_MASK) {
            return COMMAND_FAILED;
        }
        /* Reject a nonblank program unit even if the foreground state were
         * wrong. A previously failed or repeated section is never rewritten. */
        observe_begin(PROGRAM_BLANK, address, status);
        result = FlashDrv_Read1sSection(controller, dest, BOOT_PROGRAM_SIZE);
        if (observe_result(reg, result, false) != COMMAND_OK) {
            return COMMAND_FAILED;
        }
        status = reg->FSTAT;
        observe_begin(PROGRAM_SECTION, address, status);
        if ((status & FLEXRAM_MODE_MASK) != FTFC_FSTAT_RAMRDY_MASK) {
            return COMMAND_FAILED;
        }
        result = FlashDrv_ProgramSection(controller, dest, BOOT_PROGRAM_SIZE, data);
        flash_result_t outcome = observe_result(reg, result, false);
        if ((boot_ftfc_evidence.after & FLEXRAM_MODE_MASK) != FTFC_FSTAT_RAMRDY_MASK) {
            return COMMAND_FAILED;
        }
        return outcome;
    }
    if (op == PROBE_PHRASE) {
        result = FlashDrv_Read1sSection(controller, dest, BOOT_PHRASE_SIZE);
        return observe_result(reg, result, true);
    }
    if (op == PREFLIGHT_PHRASE) {
        /* Check against all FF only to observe ECC before accessing AHB.
         * A pure expected-data mismatch is not an ECC error. */
        result = FlashDrv_CheckPhrase(controller, dest, data);
        flash_result_t outcome = observe_result(reg, result, true);
        if (outcome == COMMAND_NONBLANK) {
            return COMMAND_OK;
        }
        return outcome;
    }
    if (op == VERIFY_PHRASE) {
        result = FlashDrv_CheckPhrase(controller, dest, data);
        return observe_result(reg, result, false);
    }
    return COMMAND_FAILED;
}

static flash_result_t guarded_command(flash_op_t op, uint32_t address, uint8_t *data)
{
    volatile uint32_t *vectors = (volatile uint32_t *)VECTOR_RAM;
    const uintptr_t ram_end = (uintptr_t)ram_end_marker;
    if (ram_end <= 0x1FFF0800UL || ram_end > 0x20000000UL) {
        return COMMAND_FAILED;
    }
    observe_begin(GUARD, address, cvm_mcu.flashDrv.reg->FSTAT);
    if (op == ERASE_SECTOR || op == PROGRAM_SECTION) {
        if (!boot_target_write_enabled()) {
            return COMMAND_FAILED;
        }
    }
    if (SCB->VTOR != VECTOR_RAM || !board_media_ready()) {
        return COMMAND_FAILED;
    }
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    const uint32_t nmi = vectors[2];
    const uint32_t fault = vectors[3];
    vectors[2] = (uint32_t)(uintptr_t)&flash_busy_trap;
    vectors[3] = (uint32_t)(uintptr_t)&flash_busy_trap;
    __DSB();
    __ISB();
    const flash_result_t outcome = ftfc_command(op, address, data);
    vectors[2] = nmi;
    vectors[3] = fault;
    __DSB();
    __ISB();
    __set_PRIMASK(mask);
    return outcome;
}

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
        const uint32_t phrase = address + offset;
        /* Blank media can return ECC-affected AHB bytes. Only a successful
         * controller Read1s is sufficient to produce logical FF bytes. */
        flash_result_t blank = guarded_command(PROBE_PHRASE, phrase, NULL);
        if (blank == COMMAND_OK) {
            memset(out + offset, 0xFF, BOOT_PHRASE_SIZE);
            continue;
        }
        if (blank != COMMAND_NONBLANK) {
            return false;
        }
        memset(out + offset, 0xFF, BOOT_PHRASE_SIZE);
        if (guarded_command(PREFLIGHT_PHRASE, phrase, out + offset) != COMMAND_OK) {
            return false;
        }
        observe_begin(AHB_READ, phrase, cvm_mcu.flashDrv.reg->FSTAT);
        const volatile uint8_t *source = (const volatile uint8_t *)(uintptr_t)phrase;
        for (unsigned i = 0; i < BOOT_PHRASE_SIZE; ++i) {
            out[offset + i] = source[i];
        }
        boot_ftfc_evidence.after = cvm_mcu.flashDrv.reg->FSTAT;
        /* A synchronous CPU fault can still require reset with S2 held. */
        if (FtfcReg_GetFstatAhbDedF(cvm_mcu.flashDrv.reg) != 0U ||
            FtfcReg_GetFstatAhbSecF(cvm_mcu.flashDrv.reg) != 0U) {
            return false;
        }
        if (!command_ready(cvm_mcu.flashDrv.reg, boot_ftfc_evidence.after)) {
            return false;
        }
        /* Compare the actual programmed data, not only a cached CPU value. */
        if (guarded_command(VERIFY_PHRASE, phrase, out + offset) != COMMAND_OK) {
            return false;
        }
    }
    return true;
}

static bool erase_sector(void *ctx, uint32_t address)
{
    (void)ctx;
    if (!contains(address, BOOT_SECTOR_SIZE) || address % BOOT_SECTOR_SIZE != 0U) {
        return false;
    }
    return guarded_command(ERASE_SECTOR, address, NULL) == COMMAND_OK;
}

static bool write_section(void *ctx, uint32_t address, const uint8_t *src)
{
    (void)ctx;
    if (src == NULL || !contains(address, BOOT_PROGRAM_SIZE)) {
        return false;
    }
    if (address % BOOT_PROGRAM_SIZE != 0U ||
        address % BOOT_SECTOR_SIZE > BOOT_SECTOR_SIZE - BOOT_PROGRAM_SIZE) {
        return false;
    }
    /* SDK's data pointer is not const-qualified, but ProgramSection only
     * reads the caller-owned section while copying to ordinary FlexRAM. */
    return guarded_command(PROGRAM_SECTION, address, (uint8_t *)src) == COMMAND_OK;
}

const boot_flash_t boot_target_flash = {
    .read = read_stored, .erase_sector = erase_sector, .write_section = write_section,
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
    uint32_t vectors[2];
    if (!read_stored(NULL, BOOT_APP_BASE, (uint8_t *)vectors, sizeof(vectors))) {
        return;
    }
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
    /* 只有Bootloader 在成功移交时声明支持编程会话。 */
    boot_handoff_store(BOOT_HANDOFF_AVAILABLE);
    SCB->VTOR = BOOT_APP_BASE;
    __DSB();
    __ISB();
    enter_reset(sp, reset);
}
