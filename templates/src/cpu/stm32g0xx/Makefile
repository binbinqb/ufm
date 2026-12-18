inc-y += ./

inc-y += cubemx/
obj-y += cubemx/
#obj-y += stm32g0xx_it.o

#startup.s
obj-$(CONFIG_STM32G0B1xx) += CMSIS/Device/ST/Source-$(TOOLCHAIN)/startup_stm32g0b1xx.o
obj-$(CONFIG_STM32G071xx) += CMSIS/Device/ST/Source-$(TOOLCHAIN)/startup_stm32g071xx.o
obj-$(CONFIG_STM32G030xx) += CMSIS/Device/ST/Source-$(TOOLCHAIN)/startup_stm32g030xx.o

ifeq ($(CONFIG_IAR),y)
	inc-y += CMSIS/Include/
	inc-y += CMSIS/Device/ST/Include/
	inc-y += STM32G0xx_HAL_Driver/Inc/
	obj-y += STM32G0xx_HAL_Driver/

	#icf
	icf-$(CONFIG_STM32G0B1xx) += CMSIS/Device/ST/Source-$(TOOLCHAIN)/linker/stm32g0b1xx_flash.icf
	icf-$(CONFIG_STM32G071xx) += CMSIS/Device/ST/Source-$(TOOLCHAIN)/linker/stm32g071xx_flash.icf
	icf-$(CONFIG_STM32G030xx) += CMSIS/Device/ST/Source-$(TOOLCHAIN)/linker/stm32g030xx_flash.icf
endif

#def-y += USE_FULL_LL_DRIVER
#def-y += HSE_VALUE=8000000
def-y += HSE_STARTUP_TIMEOUT=100
def-y += LSE_STARTUP_TIMEOUT=5000
#def-y += LSE_VALUE=32768
def-$(CONFIG_WITH_HSE) += EXTERNAL_CLOCK_VALUE=$(CONFIG_HSE_VALUE)
def-y += HSI_VALUE=16000000
def-y += LSI_VALUE=32000
def-y += VDD_VALUE=3300
def-y += PREFETCH_ENABLE=0
def-y += INSTRUCTION_CACHE_ENABLE=1
def-y += DATA_CACHE_ENABLE=1

def-$(CONFIG_USE_STDPERIPH)			+= USE_STDPERIPH
def-$(CONFIG_USE_HAL_DRIVER)		+= USE_HAL_DRIVER
def-$(CONFIG_USE_FULL_LL_DRIVER)	+= USE_FULL_LL_DRIVER

def-$(CONFIG_STM32G0B1xx) += STM32G0b1xx
def-$(CONFIG_STM32G071xx) += STM32G071xx
def-$(CONFIG_STM32G030xx) += STM32G030xx
