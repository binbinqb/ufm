obj-y += ucpd.o
obj-$(CONFIG_UCPD_CMD)  += ucpd_cmd.o
obj-$(CONFIG_UCPD_TRAP) += ucpd_trap.o
ifeq ($(CONFIG_CPU_STM32G0XX),y)
	obj-$(CONFIG_DRIVER_UCPD1) += stm32gx_ucpd1.o
	obj-$(CONFIG_DRIVER_UCPD2) += stm32gx_ucpd2.o
endif
