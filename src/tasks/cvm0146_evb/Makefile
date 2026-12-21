obj-y += cvm0146_evb.o cvm0146_evb_cfg.o
obj-$(CONFIG_CANIF) += canif_cfg.o comm.o

ifeq ($(CONFIG_DBC)$(CONFIG_EVB_RTE),yy)
inc-y += generated/
obj-y += evb_load_requests.o bcm_lamp.o generated/
endif
