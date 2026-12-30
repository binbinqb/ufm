"""Exercise the production CAN0 mailbox filter with register doubles."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest


class CanOrder(unittest.TestCase):
    def test_locked_mailboxes(self):
        root = Path(__file__).resolve().parents[3]
        code = (root / "src/drivers/can/can0_cvm0146.c").read_text()
        implementation = code[code.index("static int can_drop_before_tx0("):
                              code.index("static int can_flush_tx(")]
        implementation += code[code.index("static int can_discard_pending_rx("):
                               code.index("/** @brief Clear receive flags")]
        fixture = """
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#define FLEXCAN_CTRL1_TSYN_MASK 1U
#define FLEXCAN_CTRL2_TIMERSRC_MASK 2U
#define FLEXCAN_CTRL2_TSTAMPCAP_MASK 4U
#define CVM_MB_CS_CODE_RX_FULL 2U
#define CVM_MB_CS_CODE_RX_OVERRUN 6U
#define CVM_MB_CS_CODE(cs) (((cs) >> 24) & 15U)
typedef struct { uint32_t CTRL1, CTRL2, TIMER; } FlexCanRegType;
static FlexCanRegType regs;
static struct driver { FlexCanRegType *flexCanReg; } driver = {&regs};
static struct {
    struct driver *drv;
    unsigned rx_count, tx_count, tx_base;
    void *on_rx;
} dev = {&driver, 2, 1, 2, NULL};
static unsigned flags;
static uint32_t mailbox[3];
#define can_mb_ptr(i) (&mailbox[i])
#define FlexCanDrv_GetMsgObjFlag(d,i) (flags & (1U << (i)))
#define FlexCanDrv_ClearMsgObjFlag(d,i) (flags &= ~(1U << (i)))
"""
        cases = """
int main(void)
{
    /* RX0 在回绕前，RX1 在回绕后，两个邮箱均在软件看到完成位之前到达。 */
    flags = 7;
    mailbox[0] = 0x02000010;
    mailbox[1] = 0x06000010;
    assert(can_discard_pending_rx() == 0 && flags == 4);
    flags = 7;
    mailbox[0] = 0x03000010;
    assert(can_discard_pending_rx() < 0 && flags == 7);
    mailbox[2] = 10;
    mailbox[0] = 0x0200ff00;
    mailbox[1] = 0x02000100;
    assert(can_drop_before_tx0() == 0 && flags == 6);
    mailbox[2] = 0xff00;
    assert(can_drop_before_tx0() == 0 && flags == 6);
    mailbox[1] = 0x0200ff00;
    assert(can_drop_before_tx0() < 0);
    mailbox[1] = 0x02007f00;
    assert(can_drop_before_tx0() < 0);
    mailbox[1] = 0x06000100;
    assert(can_drop_before_tx0() < 0);
    flags = 0;
    assert(can_drop_before_tx0() < 0);
    flags = 4;
    regs.CTRL1 = 1;
    assert(can_drop_before_tx0() < 0);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "order.c"
            src.write_text(fixture + implementation + cases, encoding="utf8")
            exe = src.with_suffix(".exe")
            subprocess.run([os.getenv("CC", "gcc"), "-std=c99", "-Wall", "-Werror",
                            str(src), "-o", str(exe)], check=True)
            subprocess.run([exe], check=True, timeout=5)
