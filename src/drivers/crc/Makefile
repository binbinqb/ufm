obj-y += crc.o
ifeq ($(CONFIG_CRC_HW),y)
	obj-$(CONFIG_CPU_CVM0146) += crc_cvm0146.o
endif
ifeq ($(CONFIG_LIB_SHELL),y)
	obj-$(CONFIG_CRC_CMD) += crc_cmd.o
endif
