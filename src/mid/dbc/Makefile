inc-y += ./
obj-y += dbc_comm.o dbc_rx.o dbc_tx.o
ifeq ($(CONFIG_TASK_TURN_LAMP),y)
# The product owns its CAN0 matrix.
else ifneq ($(CONFIG_TASK_CVM0146_EVB)$(CONFIG_EVB_RTE),yy)
inc-y += generated/
obj-y += generated/
endif
