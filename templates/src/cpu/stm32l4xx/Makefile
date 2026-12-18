inc-y += ./
inc-y += CMSIS/Include/
inc-y += CMSIS/Device/ST/Include/
inc-y += STM32L4xx_HAL_Driver/
inc-y += cubemx/

obj-y += STM32L4xx_HAL_Driver/
obj-y += cubemx/
obj-y += stm32l4xx_it.o

obj-$(STM32L431xx) += CMSIS/Device/ST/Source/startup_stm32l431xx.o
obj-$(STM32L432xx) += CMSIS/Device/ST/Source/startup_stm32l432xx.o
obj-$(STM32L433xx) += CMSIS/Device/ST/Source/startup_stm32l433xx.o
obj-$(STM32L476xx) += CMSIS/Device/ST/Source/startup_stm32l476xx.o

#icf
icf-$(STM32L431xx) += CMSIS/Device/ST/Source/linker/stm32l431xx_flash.icf
icf-$(STM32L432xx) += CMSIS/Device/ST/Source/linker/stm32l432xx_flash.icf
icf-$(STM32L433xx) += CMSIS/Device/ST/Source/linker/stm32l433xx_flash.icf
icf-$(STM32L476xx) += CMSIS/Device/ST/Source/linker/stm32l476xx_flash.icf

def-$(CONFIG_USE_STDPERIPH)			+= USE_STDPERIPH
def-$(CONFIG_USE_HAL_DRIVER)		+= USE_HAL_DRIVER
def-$(CONFIG_USE_FULL_LL_DRIVER)	+= USE_FULL_LL_DRIVER
