/* usb_cdc_test.c
 * USB CDC functionality test and integration guide
 */
#include "usb_cdc.h"
#include "ulp/console.h"
#include "shell/cmd.h"
#include <stdio.h>

#if CONFIG_DRIVER_USB_CDC == 1

/* USB CDC Test Command */
static int cmd_usb_test_func(int argc, char *argv[])
{
    const char *usage = {
        "usage:\n"
        "usb test                   run USB CDC functionality test\n"
        "usb status                 show USB CDC status\n"
        "usb init                   reinitialize USB CDC\n"
        "usb echo <text>            echo text through USB CDC\n"
    };

    if(argc < 2) {
        printf("%s", usage);
        return -1;
    }

    if(strcmp(argv[1], "test") == 0) {
        printf("=== USB CDC Functionality Test ===\n");
        
        /* Test 1: Check USB CDC state */
        printf("1. USB CDC State: ");
        usb_cdc_state_t state = usb_cdc_get_state();
        switch(state) {
            case USB_CDC_STATE_DISCONNECTED:
                printf("Disconnected\n");
                break;
            case USB_CDC_STATE_CONNECTED:
                printf("Connected\n");
                break;
            case USB_CDC_STATE_CONFIGURED:
                printf("Configured\n");
                break;
            case USB_CDC_STATE_READY:
                printf("Ready\n");
                break;
            default:
                printf("Unknown (%d)\n", state);
                break;
        }
        
        /* Test 2: Check console registration */
        printf("2. Console Registration: ");
        console_t *usb_console = console_get("USB_CDC");
        if(usb_console) {
            printf("OK\n");
            printf("   Console name: %s\n", usb_console->name);
            if(usb_console->poll) {
                int pending = usb_console->poll(usb_console);
                printf("   Pending data: %d bytes\n", pending);
            }
        } else {
            printf("FAILED - USB_CDC console not found\n");
        }
        
        /* Test 3: List all consoles */
        printf("3. Available Consoles:\n");
        for(int i = 0;; i++) {
            const char *name = console_enum(i);
            if(name == NULL) break;
            console_t *console = console_get(name);
            console_t *current = console_get(NULL);
            printf("   %s%s\n", name, (console == current) ? " (current)" : "");
        }
        
        printf("=== Test Complete ===\n");
        return 0;
    }
    else if(strcmp(argv[1], "status") == 0) {
        printf("USB CDC Status:\n");
        printf("  State: ");
        usb_cdc_state_t state = usb_cdc_get_state();
        switch(state) {
            case USB_CDC_STATE_DISCONNECTED: printf("Disconnected\n"); break;
            case USB_CDC_STATE_CONNECTED: printf("Connected\n"); break;
            case USB_CDC_STATE_CONFIGURED: printf("Configured\n"); break;
            case USB_CDC_STATE_READY: printf("Ready\n"); break;
            default: printf("Unknown\n"); break;
        }
        
        console_t *usb_console = console_get("USB_CDC");
        if(usb_console && usb_console->poll) {
            printf("  Buffer: %d bytes pending\n", usb_console->poll(usb_console));
        }
        return 0;
    }
    else if(strcmp(argv[1], "init") == 0) {
        printf("Reinitializing USB CDC...\n");
        usb_cdc_deinit();
        usb_cdc_init();
        printf("USB CDC reinitialized\n");
        return 0;
    }
    else if(strcmp(argv[1], "echo") == 0 && argc >= 3) {
        console_t *usb_console = console_get("USB_CDC");
        if(usb_console) {
            printf("Echoing through USB CDC: ");
            for(int i = 2; i < argc; i++) {
                for(char *p = argv[i]; *p; p++) {
                    usb_console->send(usb_console, *p);
                }
                if(i < argc - 1) {
                    usb_console->send(usb_console, ' ');
                }
            }
            usb_console->send(usb_console, '\n');
            printf("Done\n");
        } else {
            printf("USB_CDC console not available\n");
        }
        return 0;
    }
    else {
        printf("%s", usage);
        return -1;
    }
}

/* Register USB test command */
const cmd_t cmd_usb = {"usb", cmd_usb_test_func, "USB CDC test and control"};
DECLARE_SHELL_CMD(cmd_usb)

#endif /* CONFIG_DRIVER_USB_CDC */
