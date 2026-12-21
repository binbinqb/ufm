ifeq ($(CONFIG_CPU_STM8L),y)
	obj-$(CONFIG_DRIVER_UART1) += uart1_stm8l.o
endif

ifeq ($(CONFIG_CPU_STM32F10X),y)
	obj-$(CONFIG_DRIVER_UART1) += uart1_stm32f10x.o
	obj-$(CONFIG_DRIVER_UART2) += uart2_stm32f10x.o
endif

ifeq ($(CONFIG_CPU_STM32G0XX),y)
	obj-$(CONFIG_DRIVER_UART1) += stm32g0xx_uart1.o
	obj-$(CONFIG_DRIVER_UART2) += stm32g0xx_uart2.o
	obj-$(CONFIG_DRIVER_UART3) += stm32g0xx_uart3.o
endif

ifeq ($(CONFIG_CPU_STM32L4XX),y)
	obj-$(CONFIG_DRIVER_UART1) += uart1_stm32l4xx.o
endif

ifeq ($(CONFIG_CPU_HC32F030),y)
	obj-$(CONFIG_DRIVER_UART0) += uart0_hc32f030.o
endif

ifeq ($(CONFIG_CPU_HC32L13X),y)
	obj-$(CONFIG_DRIVER_UART0) += uart0_hc32l13x.o
endif

ifeq ($(CONFIG_CPU_CH579),y)
	obj-$(CONFIG_DRIVER_UART0) += uart0_ch579.o
	obj-$(CONFIG_DRIVER_UART1) += uart1_ch579.o
	obj-$(CONFIG_DRIVER_UART3) += uart3_ch579.o
endif

ifeq ($(CONFIG_CPU_CH32F20X),y)
	obj-$(CONFIG_DRIVER_UART1) += ch32f20x_uart1.o
	obj-$(CONFIG_DRIVER_UART2) += ch32f20x_uart2.o
	obj-$(CONFIG_DRIVER_UART3) += ch32f20x_uart3.o
	obj-$(CONFIG_DRIVER_UART4) += ch32f20x_uart4.o
	obj-$(CONFIG_DRIVER_UART5) += ch32f20x_uart5.o
	obj-$(CONFIG_DRIVER_UART6) += ch32f20x_uart6.o
	obj-$(CONFIG_DRIVER_UART7) += ch32f20x_uart7.o
endif

ifeq ($(CONFIG_CPU_CM32M10X),y)
	obj-$(CONFIG_DRIVER_UART1) += cm32m10x_uart1.o
	obj-$(CONFIG_DRIVER_UART2) += cm32m10x_uart2.o
	obj-$(CONFIG_DRIVER_UART3) += cm32m10x_uart3.o
endif

ifeq ($(CONFIG_CPU_N32G032X),y)
	obj-$(CONFIG_DRIVER_UART1) += n32g032x_uart1.o
	obj-$(CONFIG_DRIVER_UART2) += n32g032x_uart2.o
	obj-$(CONFIG_DRIVER_UART3) += n32g032x_uart3.o
endif

obj-$(CONFIG_UART_WITH_LIN) += lin_uart.o
ifeq ($(CONFIG_LIB_SHELL),y)
	obj-$(CONFIG_UART_CMD_JLIN) += lin_jcmd.o
	obj-$(CONFIG_UART_CMD) += uart_cmd.o
endif
ifeq ($(CONFIG_CPU_HC32F460),y)
	obj-$(CONFIG_DRIVER_UART1) += uart1_hc32f460.o
endif

ifeq ($(CONFIG_CPU_CVM0146),y)
	obj-$(CONFIG_DRIVER_UART2) += cvm0146_uart2.o
endif
