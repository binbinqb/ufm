inc-y += ./
obj-y += dbc_comm.o dbc_rx.o dbc_tx.o
ifeq ($(CONFIG_EVB_RTE),y)
inc-y += generated_evb/
obj-y += comm_service.o generated_evb/
else
obj-y += generated/
endif
