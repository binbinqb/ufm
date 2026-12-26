obj-$(CONFIG_DRIVER_CRC) += crc/
obj-y += led.o
obj-$(CONFIG_DRIVER_CONSOLE) += console.o
obj-$(CONFIG_CONSOLE_FIFO) += console_fifo.o
obj-$(CONFIG_CONSOLE_BRIDGE) += console_bridge.o
obj-$(CONFIG_DRIVER_DS18B20) += ds18b20.o

obj-y += uart/
obj-y += spi/
obj-y += i2c/
obj-y += can/
obj-y += can_trcv/
obj-y += pwm/
obj-$(CONFIG_DRIVER_FLASH) += flash/
obj-$(CONFIG_DRIVER_GPIO) += gpio/
obj-y += adc/
obj-y += lcd/

obj-$(CONFIG_CPU_CVM0146) += time_cm4.o wdg/wdg_cvm0146.o
ifeq ($(CONFIG_CPU_CVM0146),y)
	obj-$(CONFIG_DRIVER_RST) += rst/
endif
