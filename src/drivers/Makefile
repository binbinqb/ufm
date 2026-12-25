obj-$(CONFIG_CPU_STM8L) += time_stm8l.o
obj-$(CONFIG_CPU_STM32F10X) += time_stm32f.o
obj-$(CONFIG_CPU_STM32L4XX) += time_stm32l.o
obj-$(CONFIG_CPU_STM32G0XX) += time_stm32g.o
obj-$(CONFIG_CPU_HC32F030) += time_hc32f030.o
obj-$(CONFIG_CPU_HC32L13X) += time_hc32f030.o
obj-$(CONFIG_CPU_HC32F460) += time_hc32f030.o
obj-$(CONFIG_CPU_CH579) += time_cm0.o
obj-$(CONFIG_CPU_CH32F20X) += time_cm3.o
obj-$(CONFIG_CPU_CM32M10X) += time_cm4.o
obj-$(CONFIG_CPU_N32G032X) += time_cm0.o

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
obj-$(CONFIG_DRIVER_RTC) += rtc/
obj-$(CONFIG_DRIVER_GPIO) += gpio/
obj-y += adc/
obj-y += dac/
obj-y += lcd/
obj-y += mac/
obj-y += ucpd/

obj-$(CONFIG_CPU_CVM0146) += time_cm4.o wdg/wdg_cvm0146.o
ifeq ($(CONFIG_CPU_CVM0146),y)
	obj-$(CONFIG_DRIVER_RST) += rst/
endif
