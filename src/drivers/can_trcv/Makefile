#
# CAN transceiver subclass drivers. The base class is header-only.
#
ifeq ($(CONFIG_CPU_CVM0146),y)
ifneq ($(filter y,$(CONFIG_DRIVER_CAN0) $(CONFIG_DRIVER_CAN1) $(CONFIG_DRIVER_CAN2) $(CONFIG_DRIVER_CAN3)),)
obj-y += can_trcv_tja1042.o can_trcv_tja1043.o
endif
endif
