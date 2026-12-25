inc-y += ./
obj-y += dbc_comm.o dbc_rx.o dbc_tx.o
ifneq ($(filter y,$(CONFIG_TASK_TURN_LAMP) $(CONFIG_TASK_EVB_BODY_DEMO)),)
# These products own their communication matrices.
else ifneq ($(CONFIG_TASK_CVM0146_EVB)$(CONFIG_EVB_RTE),yy)
inc-y += generated/
obj-y += generated/
endif
