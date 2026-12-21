ifeq ($(CONFIG_CPU_STM32F10X),y)
	obj-$(CONFIG_DRIVER_CAN1) += can1_stm32f10x.o
	obj-$(CONFIG_DRIVER_CAN2) += can2_stm32f10x.o
endif

ifeq ($(CONFIG_CPU_STM32L4XX),y)
	obj-$(CONFIG_DRIVER_CAN1) += can1_stm32f10x.o
	obj-$(CONFIG_DRIVER_CAN2) += can2_stm32f10x.o
endif

ifeq ($(CONFIG_CPU_HC32F460),y)
	obj-$(CONFIG_DRIVER_CAN1) += can1_hc32f460.o
endif

ifeq ($(CONFIG_CPU_CH32F20X),y)
	obj-$(CONFIG_DRIVER_CAN1) += can1_ch32f20x.o
	obj-$(CONFIG_DRIVER_CAN2) += can2_ch32f20x.o
endif

ifeq ($(CONFIG_CPU_STM32G0XX),y)
	obj-$(CONFIG_DRIVER_CAN1) += stm32g0xx_can1.o
	obj-$(CONFIG_DRIVER_CAN2) += stm32g0xx_can2.o
endif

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
