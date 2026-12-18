#CH32F203K8-CH32F203C6-CH32F203C8
def-$(CONFIG_CPU_CH32F203x6) += CH32F20x_D6
def-$(CONFIG_CPU_CH32F203x8) += CH32F20x_D6
#CH32F203CB-CH32F203RC-CH32F203VC
def-$(CONFIG_CPU_CH32F203xB) += CH32F20x_D8
def-$(CONFIG_CPU_CH32F203xC) += CH32F20x_D8
#CH32F207x-CH32F205x
def-$(CONFIG_CPU_CH32F205) += CH32F20x_D8C
def-$(CONFIG_CPU_CH32F207) += CH32F20x_D8C
#CH32F208x
def-$(CONFIG_CPU_CH32F208) += CH32F20x_D8W

inc-y += ./
obj-y += system_ch32f20x.o

#CMSIS
inc-y += EVT/SRC/CMSIS/
obj-y += EVT/SRC/CMSIS/core_cm3.o

#start-up
obj-$(CONFIG_CPU_CH32F203x6) += EVT/SRC/Startup/startup_ch32f20x_D6.o
obj-$(CONFIG_CPU_CH32F203x8) += EVT/SRC/Startup/startup_ch32f20x_D6.o
obj-$(CONFIG_CPU_CH32F203xB) += EVT/SRC/Startup/startup_ch32f20x_D8.o
obj-$(CONFIG_CPU_CH32F203xC) += EVT/SRC/Startup/startup_ch32f20x_D8.o
obj-$(CONFIG_CPU_CH32F205) += EVT/SRC/Startup/startup_ch32f20x_D8C.o
obj-$(CONFIG_CPU_CH32F207) += EVT/SRC/Startup/startup_ch32f20x_D8C.o
obj-$(CONFIG_CPU_CH32F208) += EVT/SRC/Startup/startup_ch32f20x_D8W.o

#StdPeriphDriver
inc-y += EVT/SRC/StdPeriphDriver/inc/
ifeq ($(CONFIG_USE_STDPERIPH),y)
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_adc.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_bkp.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_can.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_crc.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_dac.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_dbgmcu.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_dma.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_dvp.o
	obj-$(CONFIG_CPU_CH32F207) += EVT/SRC/StdPeriphDriver/src/ch32f20x_eth.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_exti.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_flash.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_fsmc.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_gpio.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_i2c.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_iwdg.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_misc.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_opa.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_pwr.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_rcc.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_rng.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_rtc.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_sdio.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_spi.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_tim.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_usart.o
	obj-y += EVT/SRC/StdPeriphDriver/src/ch32f20x_wwdg.o
endif
