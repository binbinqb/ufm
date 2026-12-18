icf-$(CONFIG_IAR) += gpio.icf

obj-y += gpio_ulp.o

obj-$(CONFIG_CPU_STM8L)     += gpio_stm8.o
obj-$(CONFIG_CPU_STM32F10X) += gpio_stm32f1.o
obj-$(CONFIG_CPU_STM32L4XX) += gpio_stm32l4.o
obj-$(CONFIG_CPU_STM32G0XX) += gpio_stm32g0.o
obj-$(CONFIG_CPU_HC32F030)  += gpio_hc32f030.o
obj-$(CONFIG_CPU_HC32L13X)  += gpio_hc32l13x.o
obj-$(CONFIG_CPU_HC32F460)  += gpio_hc32f460.o
obj-$(CONFIG_CPU_CH579)     += gpio_ch579.o
obj-$(CONFIG_CPU_CH32F20X)  += gpio_ch32f20x.o
obj-$(CONFIG_CPU_CM32M10X)  += gpio_cm32m10x.o
obj-$(CONFIG_CPU_N32G032X)  += gpio_n32g032x.o

obj-$(CONFIG_CPU_CVM0146)  += gpio_cvm0146.o

#gpio extend chip
obj-$(CONFIG_GPIO_DUMMY)	+= gpio_dummy.o
obj-$(CONFIG_GPIO_MCP)		+= gpio_mcp.o
obj-$(CONFIG_GPIO_MBI)		+= gpio_mbi.o
obj-$(CONFIG_GPIO_HC595)	+= gpio_hc595.o
obj-$(CONFIG_GPIO_PCA955X)  += gpio_pca955x.o
