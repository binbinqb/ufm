/**
 * @file console_startup.c
 * @brief Check UART2 registration before allowing Shell or log output.
 */
#include "ulp/console.h"
#include <stdio.h>
#include <string.h>

static int init_result = -1;
static unsigned sent;
static unsigned shells;

static int init(const uart_cfg_t *cfg)
{
    assert(cfg->baud == 57600);
    return init_result;
}

static int send_byte(int data)
{
    assert(data == 'A');
    ++sent;
    return 0;
}

static int available;

static int poll(void)
{
    return available;
}

static int receive(void)
{
    available = 0;
    return 255;
}

uart_bus_t uart2 = { .init = init, .send = send_byte, .recv = receive, .poll = poll };

void shell_register(console_t *console, int line, int history)
{
    assert(console != NULL);
    assert(line == 96 && history == 128);
    ++shells;
}

int main(void)
{
    uart_bus_t empty = {0};
    uart_bus_t missing_rx = { .init = init, .send = send_byte };
    assert(console_register_uart(NULL, "bad") == NULL);
    assert(console_register_uart(&uart2, NULL) == NULL);
    assert(console_register_uart(&empty, "bad") == NULL);
    console_Init();
    assert(console_get(NULL) == NULL);
    assert(console_getch() == EOF);
    assert(console_getchar() == EOF);
    assert(console_IsNotEmpty() == 0);
    console_flush();
    assert(console_enum(0) == NULL);
    assert(shells == 0);
    assert(console_putchar('A') < 0);
    assert(sent == 0);

    if (!CONFIG_CONSOLE_UART2) {
        return 0;
    }
    init_result = 0;
    assert(console_register_uart(&missing_rx, "bad") == NULL);
    console_Init();
    assert(strcmp(console_enum(0), "UART2") == 0);
    assert(shells == CONFIG_LIB_SHELL);
    assert(console_putchar('A') == 0);
    assert(sent == 1);
    available = 1;
    assert(console_getch() == 255);
    assert(console_getch() == 0);
    console_unregister("UART2");
    return 0;
}
