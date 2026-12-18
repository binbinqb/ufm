def-y += N32G032
inc-y += ./

#CMSIS
inc-y += firmware/CMSIS/core/
inc-y += firmware/CMSIS/device/
#obj-y += firmware/CMSIS/device/system_n32g032.o
obj-y += system_n32g032.o
obj-y += firmware/CMSIS/device/startup/startup_n32g032.o

#std_periph_driver
inc-y += firmware/n32g032_std_periph_driver/inc/
ifeq ($(CONFIG_USE_STDPERIPH),y)
	obj-y += firmware/n32g032_std_periph_driver/src/misc.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_adc.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_beeper.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_can.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_comp.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_crc.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_dbg.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_dma.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_exti.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_flash.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_gpio.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_hdiv.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_i2c.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_iwdg.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_lptim.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_lpuart.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_opamp.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_pwr.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_rcc.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_rtc.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_spi.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_sqrt.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_tim.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_tsc.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_usart.o
	obj-y += firmware/n32g032_std_periph_driver/src/n32g032_wwdg.o
endif
