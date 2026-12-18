obj-$(CONFIG_ADC_CMD)   += adc_cmd.o
obj-$(CONFIG_ADC_SCOPE) += adc_scope.o

ifeq ($(CONFIG_CPU_HC32L13X),y)
	obj-$(CONFIG_DRIVER_ADC0) += adc0_hc32l13x.o
endif

ifeq ($(CONFIG_CPU_STM8L),y)
	obj-$(CONFIG_DRIVER_ADC1) += adc1_stm8l.o
endif

ifeq ($(CONFIG_CPU_CM32M10X),y)
	obj-$(CONFIG_DRIVER_ADC0) += adc0_cm32m10x.o
endif

ifeq ($(CONFIG_CPU_N32G032X),y)
	obj-$(CONFIG_DRIVER_ADC0) += adc0_n32g032x.o
endif

ifeq ($(CONFIG_CPU_CH32F20X),y)
	obj-$(CONFIG_DRIVER_ADC0) += adc0_ch32f20x.o
endif

ifeq ($(CONFIG_CPU_STM32G0XX),y)
	obj-$(CONFIG_DRIVER_ADC0) += adc0_stm32g0xx.o
endif
