obj-$(CONFIG_CPU_STM32F10X) += flash_stm32f1.o
obj-$(CONFIG_CPU_STM32G0XX) += flash_stm32g0.o
obj-$(CONFIG_CPU_STM32F40X) += flash_stm32f4.o
obj-$(CONFIG_CPU_ADUC706X) += flash_aduc706x.o
obj-$(CONFIG_CPU_STM32L4XX) += flash_stm32l4.o
obj-$(CONFIG_CPU_HC32L13X) += flash_hc32l13x.o
obj-$(CONFIG_CPU_HC32F460) += flash_hc32f460.o
obj-$(CONFIG_CPU_STM8L) += eeprom_stm8l.o
obj-$(CONFIG_CPU_CH579) += flash_ch579.o
obj-$(CONFIG_CPU_CH32F20X) += flash_ch32f20x.o
obj-$(CONFIG_CPU_N32G032X) += flash_n32g032x.o

ifeq ($(CONFIG_CPU_CVM0146),y)
	obj-y += flash_cvm0146.o
else ifeq ($(CONFIG_FLASH_NVM),y)
	obj-y += nvm.o
	icf-$(CONFIG_IAR) += nvm.icf
endif
