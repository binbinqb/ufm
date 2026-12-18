ifeq ($(CONFIG_CPU_STM8L),y)
	obj-$(CONFIG_DRIVER_SPI1) += spi1_stm8l.o
endif

ifeq ($(CONFIG_CPU_STM32L4XX),y)
	obj-$(CONFIG_DRIVER_SPI1) += spi1_stm32l4xx.o
	obj-$(CONFIG_DRIVER_SPI2) += spi2_stm32l4xx.o
endif

ifeq ($(CONFIG_CPU_STM32G0XX),y)
	obj-$(CONFIG_DRIVER_SPI1) += spi1_stm32l4xx.o
	obj-$(CONFIG_DRIVER_SPI2) += spi2_stm32l4xx.o
endif

ifeq ($(CONFIG_CPU_STM32F10X),y)
	obj-$(CONFIG_DRIVER_SPI1) += spi1_stm32f1xx.o
	obj-$(CONFIG_DRIVER_SPI2) += spi2_stm32f1xx.o
	obj-$(CONFIG_DRIVER_SPI3) += spi3_stm32f1xx.o
endif

ifeq ($(CONFIG_CPU_HC32L13X),y)
	obj-$(CONFIG_DRIVER_SPI0) += spi0_hc32l13x.o
endif

ifeq ($(CONFIG_CPU_HC32F460),y)
	obj-$(CONFIG_DRIVER_SPI1) += spi1_hc32f460.o
	obj-$(CONFIG_DRIVER_SPI2) += spi2_hc32f460.o
	obj-$(CONFIG_DRIVER_SPI3) += spi3_hc32f460.o
	obj-$(CONFIG_DRIVER_SPI4) += spi4_hc32f460.o
endif

ifeq ($(CONFIG_CPU_CH32F20X),y)
	obj-$(CONFIG_DRIVER_SPI1) += spi1_ch32f20x.o
	obj-$(CONFIG_DRIVER_SPI2) += spi2_ch32f20x.o
	obj-$(CONFIG_DRIVER_SPI3) += spi3_ch32f20x.o
endif

obj-$(CONFIG_DRIVER_74HCT595) += 74hct595.o
obj-$(CONFIG_DRIVER_MBI5025) += mbi5025.o
obj-$(CONFIG_DRIVER_MCP23S17) += mcp23s17.o
obj-$(CONFIG_DRIVER_TM770X) += tm770x.o
obj-$(CONFIG_DRIVER_NRF24) += nrf24.o
obj-$(CONFIG_DRIVER_LISxDH) += LISxDH.o
obj-$(CONFIG_DRIVER_WS2812) += ws2812.o

ifeq ($(CONFIG_CPU_CVM0146),y)
	obj-$(CONFIG_DRIVER_SPI1) += spi1_cvm0146.o
endif
