obj-y += cvm0146_evb.o cvm0146_evb_cfg.o evb_io.o
obj-$(CONFIG_CANIF) += canif_cfg.o comm.o

ifeq ($(CONFIG_LIB_SHELL),y)
ifeq ($(CONFIG_CANIF)$(CONFIG_CANIF_CMD),yy)
obj-y += comm_cmd.o
endif
ifneq ($(filter yy,$(CONFIG_DRIVER_SPI1)$(CONFIG_EVB_LIS_CMD) $(CONFIG_DRIVER_PWM2)$(CONFIG_EVB_RGB_CMD) $(CONFIG_DRIVER_I2C0)$(CONFIG_EVB_EEPROM_CMD)),)
obj-y += evb_cmd.o
endif
endif

ifeq ($(CONFIG_CANIF)$(CONFIG_DBC)$(CONFIG_EVB_RTE),yyy)
inc-y += generated/
obj-y += evb_load_requests.o bcm_lamp.o generated/
endif
