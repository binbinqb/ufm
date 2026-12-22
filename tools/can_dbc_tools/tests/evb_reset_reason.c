/* Verify the CVM0146 recent reset snapshot against fixed EVB wire values. */
#include <assert.h>
#include "ulp/sys.h"
#include "rcm_reg.h"
#include "cvm0146_evb_cfg.h"
#include "app_signals.h"
#include "dbc_generated_can1.h"
#include "rte_comm.h"

struct mock_mcu cvm_mcu;

static uint8_t transmitted_reason(void)
{
    struct dbc_generated_can1_evb_uptime_t snapshot;
    uint8_t bytes[8];
    assert(rte_prepare_can1_evb_uptime(&snapshot));
    assert(dbc_generated_can1_evb_uptime_pack(bytes, &snapshot, sizeof(bytes)) == 8);
    return bytes[5] & 0x0fu; /* DBC start bit 40, four little-endian bits. */
}

int main(void)
{
    static const struct { uint32_t flags; uint8_t expected; } cases[] = {
        {0x0000u, 15}, {0x2000u, 0}, {0x3008u, 0}, {0x0001u, 1},
        {0x0002u, 2}, {0x1000u, 3}, {0x0010u, 4}, {0x0008u, 15},
        {0x0808u, 15}, {0x0009u, 15}, {0x0003u, 15}, {0x0004u, 15},
        {0x2001u, 15}, {0x8000u, 15}
    };

    app_signal_init();
    assert(transmitted_reason() == 15);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        RcmRegType regs = {.RST_FLAG = cases[i].flags, .RST_SFLAG = 0x3fffu};
        cvm_mcu.resetDrv.rcmReg = &regs;
        assert(app_signal_write_reset_reason(evb_reset_reason()));
        assert(transmitted_reason() == cases[i].expected);
        assert(regs.RST_SFLAG == 0x3fffu);
    }
    return 0;
}
