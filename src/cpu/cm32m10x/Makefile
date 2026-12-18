def-y += CM32M101A
def-y += ARM_MATH_CM4
inc-y += ./

#CMSIS
inc-y += firmware/CMSIS/core/
inc-y += firmware/CMSIS/device/
obj-y += firmware/CMSIS/device/startup/startup_cm32m101a.o
obj-y += firmware/CMSIS/device/system_cm32m101a.o

#StdPeriphDriver
inc-y += firmware/cm32m101a_std_periph_driver/inc/
ifeq ($(CONFIG_USE_STDPERIPH),y)
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_adc.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_can.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_comp.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_crc.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_dac.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_dbg.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_dma.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_exti.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_flash.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_gpio.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_i2c.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_iwdg.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_lcd.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_lprcnt.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_lptim.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_lpuart.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_opamp.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_pwr.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_rcc.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_rtc.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_spi.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_tim.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_tsc.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_usart.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/cm32m101a_wwdg.o
	obj-y += firmware/cm32m101a_std_periph_driver/src/misc.o
endif
