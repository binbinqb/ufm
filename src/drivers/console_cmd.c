/* console_cmd.c
 * Console switching command for dual interface support
 */
#include "ulp/console.h"
#include "shell/cmd.h"
#include <stdio.h>
#include <string.h>

#if CONFIG_LIB_SHELL == 1

static int cmd_console_func(int argc, char *argv[])
{
    const char *usage = {
        "usage:\n"
        "console                    list all available consoles\n"
        "console <name>             switch to specified console\n"
        "console status             show current console status\n"
    };

    if(argc == 1) {
        /* List all available consoles */
        printf("Available consoles:\n");
        for(int i = 0;; i++) {
            const char *name = console_enum(i);
            if(name == NULL) break;
            
            console_t *console = console_get(name);
            console_t *current = console_get(NULL);  // Get current console
            
            printf("  %d: %s", i, name);
            if(console == current) {
                printf(" (current)");
            }
            
            /* Show console status */
            if(console && console->poll) {
                int pending = console->poll(console);
                if(pending > 0) {
                    printf(" [%d chars pending]", pending);
                }
            }
            printf("\n");
        }
        return 0;
    }
    else if(argc == 2) {
        if(strcmp(argv[1], "status") == 0) {
            /* Show current console status */
            console_t *current = console_get(NULL);
            if(current) {
                printf("Current console: %s\n", current->name);
                if(current->poll) {
                    int pending = current->poll(current);
                    printf("Pending characters: %d\n", pending);
                }
                
                /* Show USB CDC specific status */
#if CONFIG_DRIVER_USB_CDC == 1
                if(strcmp(current->name, "USB_CDC") == 0) {
                    printf("USB CDC State: ");
                    switch(usb_cdc_get_state()) {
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
                            printf("Unknown\n");
                            break;
                    }
                }
#endif
            } else {
                printf("No console selected\n");
            }
            return 0;
        }
        else {
            /* Switch to specified console */
            console_t *new_console = console_get(argv[1]);
            if(new_console) {
                console_t *old_console = console_select(new_console);
                printf("Console switched from %s to %s\n", 
                       old_console ? old_console->name : "none", 
                       new_console->name);
                return 0;
            } else {
                printf("Console '%s' not found\n", argv[1]);
                printf("%s", usage);
                return -1;
            }
        }
    }
    else {
        printf("%s", usage);
        return -1;
    }
}

/* Register console command */
const cmd_t cmd_console = {"console", cmd_console_func, "console interface management"};
DECLARE_SHELL_CMD(cmd_console)

#endif /* CONFIG_LIB_SHELL */
