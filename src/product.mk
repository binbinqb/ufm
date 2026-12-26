# Select the legacy matrix only for the EVB without product-owned RTE bindings.
override UFM_DBC_BENCH_MATRIX := n
ifeq ($(CONFIG_TASK_CVM0146_EVB)$(CONFIG_CANIF)$(CONFIG_DBC),yyy)
ifneq ($(CONFIG_EVB_RTE),y)
override UFM_DBC_BENCH_MATRIX := y
endif
endif
