ifeq ($(CONFIG_CPU_CVM0146),y)
	obj-$(CONFIG_DRIVER_CAN0) += can0_cvm0146.o
	obj-$(CONFIG_DRIVER_CAN1) += can1_cvm0146.o
	obj-$(CONFIG_DRIVER_CAN2) += can2_cvm0146.o
	obj-$(CONFIG_DRIVER_CAN3) += can3_cvm0146.o
endif

ifeq ($(CONFIG_LIB_SHELL),y)
	obj-$(CONFIG_CAN_CMD) += can_cmd.o
	obj-$(CONFIG_CMD_JCAN)  += can_jcmd.o
endif
