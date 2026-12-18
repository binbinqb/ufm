inc-y += ./
inc-y += CMSIS/Include/
inc-y += CMSIS/Device/ST/Include/
inc-y += STM32F1xx_HAL_Driver/
inc-y += cubemx/

obj-y += STM32F1xx_HAL_Driver/
obj-y += cubemx/
obj-y += stm32f1xx_it.o

#startup.s
obj-$(STM32F103xE) += CMSIS/Device/ST/Source/startup_stm32f103xe.o
obj-$(STM32F105xC) += CMSIS/Device/ST/Source/startup_stm32f105xc.o
obj-$(STM32F107xC) += CMSIS/Device/ST/Source/startup_stm32f107xc.o

#icf
icf-$(STM32F103xE) += CMSIS/Device/ST/Source/linker/stm32f103xe_flash.icf
icf-$(STM32F105xC) += CMSIS/Device/ST/Source/linker/stm32f105xc_flash.icf
icf-$(STM32F107xC) += CMSIS/Device/ST/Source/linker/stm32f107xc_flash.icf

def-$(CONFIG_USE_STDPERIPH)			+= USE_STDPERIPH
def-$(CONFIG_USE_HAL_DRIVER)		+= USE_HAL_DRIVER
def-$(CONFIG_USE_FULL_LL_DRIVER)	+= USE_FULL_LL_DRIVER
