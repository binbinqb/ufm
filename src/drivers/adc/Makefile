ifeq ($(CONFIG_LIB_SHELL),y)
	obj-$(CONFIG_ADC_CMD)   += adc_cmd.o
ifeq ($(CONFIG_ADC_CMD),y)
	obj-$(CONFIG_ADC_SCOPE) += adc_scope.o
endif
endif

ifeq ($(CONFIG_CPU_CVM0146),y)
	ifneq ($(filter y,$(CONFIG_DRIVER_ADC0) $(CONFIG_DRIVER_ADC1)),)
		obj-y += adc_cvm0146_common.o
	endif
	obj-$(CONFIG_DRIVER_ADC0) += adc0_cvm0146.o
	obj-$(CONFIG_DRIVER_ADC1) += adc1_cvm0146.o
endif
