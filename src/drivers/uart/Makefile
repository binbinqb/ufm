obj-$(CONFIG_UART_WITH_LIN) += lin_uart.o
ifeq ($(CONFIG_LIB_SHELL),y)
	obj-$(CONFIG_UART_CMD_JLIN) += lin_jcmd.o
	obj-$(CONFIG_UART_CMD) += uart_cmd.o
endif

ifeq ($(CONFIG_CPU_CVM0146),y)
	obj-$(CONFIG_DRIVER_UART2) += cvm0146_uart2.o
endif
