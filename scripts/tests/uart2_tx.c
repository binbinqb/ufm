/**
 * @file uart2_tx.c
 * @brief Exercise the UART2 driver with a simulated data register and IRQ.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

typedef int UartDrvType;
static struct { int uartDrv2, clockDrv; } cvm_mcu;
typedef struct { bool gating; int source, div; } ClockDrv_ModuleClkConfigType;
typedef struct {
    struct { uint32_t baudRate, busClockFreq; } basicParameters;
} UartDrv_InitCfgType;

enum { UARTDRV_STATUS_TDRE, UARTDRV_STATUS_ORE, UARTDRV_ISR_SRC_TX_EMPTY,
       UARTDRV_ISR_SRC_RX_FULL, CLOCKDRV_FIRC, CLOCKDRV_FIRC_DIV2, CLOCKDRV_UART2 };
static bool ready;
static bool tx_irq;
static unsigned mask;
static unsigned reads;
static unsigned written;
static uint8_t wire[64];

#define __DMB() ((void)0)
#define __get_PRIMASK() mask
#define __disable_irq() (mask = 1)
#define __set_PRIMASK(value) (mask = (value))
#define ClockDrv_ConfigureClock(obj, source, cfg) ((cfg)->gating)
#define ClockDrv_GetFreq(obj, source, freq) true
#define NVIC_DisableIRQ(id) ((void)0)
#define NVIC_ClearPendingIRQ(id) ((void)0)
#define NVIC_EnableIRQ(id) ((void)0)
#define UartDrv_GetDefaultConfig(cfg) ((void)(cfg))
#define UartDrv_SetConfig(obj, cfg) ((void)(cfg))
#define UartDrv_SetTxWater(obj, value) ((void)0)
#define UartDrv_SetRxWater(obj, value) ((void)0)
#define UartDrv_GetRxCounter(obj) 0
#define UartDrv_RxData(obj) 0
#define UartDrv_ClearStatus(obj, flag) ((void)0)

static void UartDrv_SetInterruptReq(UartDrvType *uart, unsigned source, bool enabled)
{
    assert(uart == &cvm_mcu.uartDrv2);
    if (source == UARTDRV_ISR_SRC_TX_EMPTY) {
        tx_irq = enabled;
    }
}

static bool UartDrv_GetStatus(UartDrvType *uart, unsigned flag)
{
    assert(uart == &cvm_mcu.uartDrv2);
    if (flag != UARTDRV_STATUS_TDRE) {
        return false;
    }
    ++reads;
    return ready;
}

static void UartDrv_TxData(UartDrvType *uart, uint8_t byte)
{
    assert(uart == &cvm_mcu.uartDrv2);
    assert(ready && written < sizeof(wire));
    wire[written++] = byte;
}

#include "../../src/drivers/uart/cvm0146_uart2.c"

int main(void)
{
    uart_cfg_t cfg = UART_CFG_DEF;
    assert(uart2.init(&cfg) == 0);
    assert(!tx_irq && mask == 0);
#if CONFIG_UART2_TXFIFO_SZ > 0
    mask = 1;
    assert(uart2.send(0) == 0);
    assert(mask == 1 && tx_irq && uart2_tx_pending());
    mask = 0;
    UART2_RxTx_Handler();
    assert(written == 0 && tx_irq);
    for (unsigned i = 1; i < CONFIG_UART2_TXFIFO_SZ - 1; ++i) {
        assert(uart2.send(i) == 0);
    }
    assert(uart2.send(255) == -1 && tx_rejected == 1);
    ready = true;
    for (unsigned i = CONFIG_UART2_TXFIFO_SZ - 1; i < 32; ++i) {
        UART2_RxTx_Handler();
        assert(uart2.send(i) == 0 && mask == 0);
    }
    while (tx_irq) {
        UART2_RxTx_Handler();
    }
    assert(written == 32 && !uart2_tx_pending());
    for (unsigned i = 0; i < written; ++i) {
        assert(wire[i] == i);
    }
    assert(uart2.send(255) == 0 && tx_irq);
    UART2_RxTx_Handler();
    assert(written == 33 && wire[32] == 255 && !tx_irq);
#else
    assert(uart2.send(1) == -1 && tx_rejected == 1);
    assert(reads == 100000 && written == 0);
    ready = true;
    assert(uart2.send(255) == 0);
    assert(written == 1 && wire[0] == 255 && !tx_irq);
#endif
    return 0;
}
