obj-y += ulib.o
obj-y += geometry.o
obj-y += bitops.o
obj-y += circbuf.o
obj-$(CONFIG_COMMON_CRC8)  += crc8.o
ifeq ($(CONFIG_DRIVER_CRC),y)
obj-y += crc16.o crc32.o
else
obj-$(CONFIG_COMMON_CRC16) += crc16.o
obj-$(CONFIG_COMMON_CRC32) += crc32.o
endif
obj-$(CONFIG_COMMON_CRC_POSIX) += posix_crc.o
obj-$(CONFIG_COMMON_CJSON)  += cJSON.o
obj-$(CONFIG_COMMON_DDS)    += dds.o
obj-$(CONFIG_FONT_ASC16X08) += font_asc16x08.o font.o
obj-$(CONFIG_FONT_ASC20X10) += font_asc20x10.o font.o
obj-$(CONFIG_FONT_ASC24X12) += font_asc24x12.o font.o
obj-$(CONFIG_FONT_ASC28X14) += font_asc28x14.o font.o
obj-$(CONFIG_FONT_ASC32X16) += font_asc32x16.o font.o
