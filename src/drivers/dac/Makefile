ifeq ($(CONFIG_LIB_SHELL),y)
	obj-$(CONFIG_DAC_CMD) += dac_cmd.o
endif
ifeq ($(CONFIG_CPU_STM32G0XX),y)
	obj-$(CONFIG_DRIVER_DAC0) += stm32g0xx_dac0.o
endif

ifeq ($(CONFIG_CPU_CH32F20X),y)
	obj-$(CONFIG_DRIVER_DAC0) += ch32f20x_dac0.o
endif
