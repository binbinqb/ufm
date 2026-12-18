obj-$(CONFIG_IAR) += iar/
obj-$(CONFIG_UV5) += uv5/
inc-$(CONFIG_UV5) += uv5/

obj-y += common/
inc-y += common/

obj-y += sys/
inc-y += sys/

ifeq ($(CONFIG_WITH_RTOS),y)
	obj-$(CONFIG_RTOS_TOS) += tos/
endif

obj-$(CONFIG_LIB_SHELL) += shell/
obj-$(CONFIG_LIB_LWIP) += lwip/
