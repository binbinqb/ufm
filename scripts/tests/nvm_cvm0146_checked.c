/**
 * @file    nvm_cvm0146_checked.c
 * @brief   Exercise the product FEE binding through the real checked DFlash driver and vendor initialization.
 * @author  binbina <qingbinjia@qq.com>
 */
/* One OS process per scenario. Reuse the D05 FTFC model; the counter below
 * records commands at launch, not successful jobs reported by the software. */
#define main d05_fixture_main
#define host_launch model_launch
#include "flash_cvm0146_test.c"
#undef host_launch
#undef main
#include "nvm_cvm0146.c"
#if !defined(TEST_HISTORICAL_DRIVER)
#include "nvm_fee_v1.c"
#endif

static unsigned programs;
static unsigned erases;
static unsigned commands;

void host_launch(FtfcRegType *reg, uint8_t value)
{
    /* The D05 trace is a 32-command window. Long cold boots need counters,
     * not an unbounded log. Fault vectors use only the first window. */
    if (launched == sizeof(trace) / sizeof(trace[0])) {
        launched = 0;
    }
    ++commands;
    if (reg->FCCOB[0] == FLASHDRV_OPCMD_PRSPGM) {
        ++programs;
    }
    if (reg->FCCOB[0] == FLASHDRV_OPCMD_SCTERS) {
        ++erases;
    }
    model_launch(reg, value);
}

static void pump(void)
{
    for (unsigned i = 0U; i < 200U; ++i) {
        cvm_nvm_update();
    }
}

static int all_bytes(const void *data, size_t size, uint8_t value)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < size; ++i) {
        if (p[i] != value) {
            return 0;
        }
    }
    return 1;
}

static int copy_image(const char *file, int save)
{
    FILE *fp;
    size_t count;
    if (save) {
        fp = fopen(file, "wb");
    } else {
        fp = fopen(file, "rb");
    }
    if (fp == NULL) {
        return 0;
    }
    if (save) {
        count = fwrite((const void *)FEE_BASE, 1, FEE_END - FEE_BASE, fp);
    } else {
        count = fread((void *)FEE_BASE, 1, FEE_END - FEE_BASE, fp);
        if (fgetc(fp) != EOF) {
            count = 0;
        }
    }
    return fclose(fp) == 0 && count == FEE_END - FEE_BASE;
}

int main(int argc, char **argv)
{
    uint8_t *base = (void *)FEE_BASE;
    uint8_t *end = (void *)FEE_END;
    uint8_t data[BUFFER_BYTES] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    flash_timeout_info_t timeout;
    VERIFY(argc >= 2 && map_medium());
    const char *test = argv[1];
    regs.FSTAT = FTFC_FSTAT_FL_DONE_MASK | FTFC_FSTAT_CCIF_MASK;
    FlashDrv_Init(&cvm_mcu.flashDrv, &regs);
    simulate_medium = 1;

    if (strcmp(test, "raw-ff") == 0) {
        VERIFY(fetch(base + 1, data, 14) == FLS_STATE_OK);
        VERIFY(all_bytes(data, 14, 0xff) && commands == 2);
    } else if (strcmp(test, "probe") == 0) {
        VERIFY(writable(base, 8) == FLS_STATE_OK);
        base[4] = 0x57;
        VERIFY(writable(base, 8) == FLS_STATE_NOT_WRITABLE);
        flags[2] = FTFC_FSTAT_ACCERR_MASK | FTFC_FSTAT_MGSTAT0_MASK;
        VERIFY(writable(base, 8) == FLS_STATE_READ_BACK_FAIL);
        VERIFY(commands == 3 && erases == 0 && programs == 0);
    } else if (strcmp(test, "write-erase") == 0) {
        VERIFY(program(end - 8, data, 8) == FLS_STATE_OK);
        VERIFY(programs == 1 && commands == 3);
        VERIFY(program(end - 8, data, 8) == FLS_STATE_NOT_WRITABLE);
        VERIFY(fetch(end - 8, data + 8, 8) == FLS_STATE_OK && memcmp(data, data + 8, 8) == 0);
        VERIFY(erase_sector(end - FLASH_PAGE_SZ) == FLS_STATE_OK);
        VERIFY(writable(end - 8, 8) == FLS_STATE_OK && erases == 1 && programs == 1);
    } else if (strcmp(test, "bounds") == 0) {
        VERIFY(writable((void *)(FEE_BASE - 8U), 8) != FLS_STATE_OK);
        VERIFY(writable(end - 8, 16) != FLS_STATE_OK && writable(base, 7) != FLS_STATE_OK);
        VERIFY(fetch(end - 1, data, 2) != FLS_STATE_OK && fetch(end, data, 1) != FLS_STATE_OK);
        VERIFY(program(base + 1, data, 8) != FLS_STATE_OK && program(base, data, 7) != FLS_STATE_OK);
        VERIFY(program(end, data, 8) != FLS_STATE_OK && program(base, NULL, 8) != FLS_STATE_OK);
        VERIFY(erase_sector((void *)(FEE_BASE - FLASH_PAGE_SZ)) != FLS_STATE_OK);
        VERIFY(erase_sector(base + 8) != FLS_STATE_OK && erase_sector(end) != FLS_STATE_OK);
        VERIFY(commands == 0);
    } else if (strcmp(test, "program-error") == 0) {
        flags[0] = FTFC_FSTAT_ACCERR_MASK;
        VERIFY(program(base, data, 8) == FLS_STATE_PROGRAM_FAIL);
        VERIFY(commands == 1 && programs == 0 && erases == 0);
    } else if (strcmp(test, "erase-error") == 0) {
        base[0] = 0x5a;
        flags[0] = FTFC_FSTAT_PVIOL_MASK | FTFC_FSTAT_MGSTAT0_MASK;
        VERIFY(erase_sector(base) == FLS_STATE_ERASE_FAIL);
        VERIFY(commands == 1 && erases == 0 && base[0] == 0x5a);
    } else if (strcmp(test, "eee") == 0 || strcmp(test, "prior-ecc") == 0) {
        if (strcmp(test, "eee") == 0) {
            cvm_mcu.flashDrv.eeevld = true;
            VERIFY(fetch(base, data, 8) == FLS_STATE_READ_BACK_FAIL);
        } else {
            regs.FSTAT |= FTFC_FSTAT_AHB_DEDF_MASK;
            VERIFY(fetch(base, data, 8) == FLS_STATE_ECC_ERROR);
        }
        cvm_nvm_init();
        pump();
        VERIFY(Fee_GetStatus(&fee) == FEE_STATUS_ERROR);
        VERIFY(writable(base, 8) != FLS_STATE_NOT_WRITABLE);
        VERIFY(program(base, data, 8) != FLS_STATE_OK && erase_sector(base) != FLS_STATE_OK);
        VERIFY(commands == 0 && all_bytes(base, FEE_END - FEE_BASE, 0xff));
    } else if (strcmp(test, "late") == 0) {
        stuck = 2; /* The phrase PROGRAM itself times out, not the prior blank probe. */
        VERIFY(program(base, data, 8) == FLS_STATE_UNKNOW);
        VERIFY(programs == 1 && commands == 2);
        VERIFY(flash_observe_timeout(&timeout) && timeout.opcode == FLASHDRV_OPCMD_PRSPGM);
        VERIFY(timeout.address == FEE_BASE && !timeout.completed_late);
        regs.FSTAT |= FTFC_FSTAT_CCIF_MASK;
        VERIFY(flash_observe_timeout(&timeout) && timeout.completed_late);
        VERIFY(fetch(base, data, 8) == FLS_STATE_UNKNOW);
        cvm_nvm_init();
        pump();
        VERIFY(Fee_GetStatus(&fee) == FEE_STATUS_ERROR);
        VERIFY(program(base, data, 8) == FLS_STATE_UNKNOW && erase_sector(base) == FLS_STATE_UNKNOW);
        VERIFY(commands == 2 && programs == 1 && erases == 0);
    } else if (strcmp(test, "unknown-sector") == 0) {
        base[FLASH_PAGE_SZ + 700U] = 0x19; /* blank headers do not authorize format */
        cvm_nvm_init();
        pump();
        VERIFY(Fee_GetStatus(&fee) == FEE_STATUS_ERROR);
        VERIFY(programs == 0 && erases == 0 && base[FLASH_PAGE_SZ + 700U] == 0x19);
    } else if (strcmp(test, "save-value") == 0 || strcmp(test, "load-value") == 0 ||
               strcmp(test, "damage-crc") == 0 || strcmp(test, "load-bad") == 0) {
        VERIFY(argc == 3);
        if (strcmp(test, "save-value") != 0) {
            VERIFY(copy_image(argv[2], 0));
        }
        cvm_nvm_init();
        pump();
        VERIFY(Fee_GetStatus(&fee) == FEE_STATUS_IDLE);
        if (strcmp(test, "save-value") == 0) {
            memset(data, 0xff, CVM_NVM_SIZE);
            VERIFY(Nvm_Write(&cvm_nvm, CVM_NVM_BLOCK, data) == NVM_RETURN_OK);
            pump();
            VERIFY(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
            VERIFY(copy_image(argv[2], 1));
        } else if (strcmp(test, "load-bad") == 0) {
            VERIFY(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_INTEGRITY_FAILED);
            VERIFY(memcmp(ram, defaults, CVM_NVM_SIZE) == 0 && programs == 0 && erases == 0);
        } else {
            VERIFY(Nvm_GetBlockStatus(&cvm_nvm, CVM_NVM_BLOCK) == NVM_REQ_OK);
            VERIFY(all_bytes(ram, CVM_NVM_SIZE, 0xff) && programs == 0 && erases == 0);
            if (strcmp(test, "damage-crc") == 0) {
                VERIFY(block_info.phyAddr != NULL);
                block_info.phyAddr[CVM_NVM_SIZE] ^= 1U; /* Host medium fault, not a Flash operation. */
                VERIFY(copy_image(argv[2], 1));
            }
        }
    } else if (strcmp(test, "save-ff") == 0 || strcmp(test, "load-ff") == 0) {
        VERIFY(argc == 3);
        if (strcmp(test, "load-ff") == 0) {
            VERIFY(copy_image(argv[2], 0));
        }
        cvm_nvm_init();
        pump();
        VERIFY(Fee_GetStatus(&fee) == FEE_STATUS_IDLE);
        if (strcmp(test, "save-ff") == 0) {
            memset(data, 0xff, sizeof(data));
            VERIFY(Fee_Write(&fee, CVM_NVM_BLOCK, data, NULL) == FEE_RETURN_OK);
            pump();
            VERIFY(Fee_GetJobResult(&fee) == FEE_JOB_RESULT_OK && programs > 0);
            VERIFY(copy_image(argv[2], 1));
        } else {
            VERIFY(programs == 0 && erases == 0 && block_info.phyAddr != NULL);
            VERIFY(Fee_Read(&fee, CVM_NVM_BLOCK, 0, data, NULL) == FEE_RETURN_OK);
            pump();
            VERIFY(Fee_GetJobResult(&fee) == FEE_JOB_RESULT_OK && all_bytes(data, sizeof(data), 0xff));
            /* FEE delivers raw bytes; this is not an assertion that the product CRC is valid. */
            VERIFY(programs == 0 && erases == 0);
        }
    } else {
        return 2;
    }
    printf("%s: OK (%u commands, %u programs, %u erases) trace=%08lx medium=%08lx\n",
           test, commands, programs, erases, (unsigned long)command_hash, (unsigned long)medium_hash());
    return 0;
}
