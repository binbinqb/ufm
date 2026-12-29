inc-y               += include/pt-1.4/
obj-y				+= cpu/
obj-y				+= drivers/
obj-y				+= lib/
obj-y				+= tasks/

ifneq ($(filter y,$(CONFIG_TASK_CVM0146_EVB) $(CONFIG_TASK_TURN_LAMP) $(CONFIG_TASK_EVB_BODY_DEMO)),)
	inc-y += boards/cvm0146_evb/
	obj-y += boards/cvm0146_evb/
endif

ifeq ($(CONFIG_CPU_CVM0146)$(CONFIG_DRIVER_FLASH)$(CONFIG_FLASH_NVM),yyy)
	obj-y += mid/nvm/
endif

ifeq ($(CONFIG_CANIF),y)
	inc-y += mid/canif/
	obj-y += mid/canif/
	obj-$(CONFIG_EVB_BODY_DEMO_NM_PROBE) += mid/can_nm/
	obj-$(CONFIG_CAN_MANAGED) += mid/can_sm/ mid/com_m/
	obj-$(CONFIG_DBC) += mid/dbc/
	obj-$(CONFIG_ISOTP) += mid/isotp/
	obj-$(CONFIG_UDS) += mid/uds/
endif

#please call these macros in startup.S
ifeq ($(CONFIG_UV5),y)
	def-y += STACK_SIZE=0x$(CONFIG_STACK_SIZE)
	def-y += HEAP_SIZE=0x$(CONFIG_HEAP_SIZE)
endif
