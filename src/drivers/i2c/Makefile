ifeq ($(CONFIG_CPU_STM8L),y)
	obj-$(CONFIG_DRIVER_I2C1) += i2c1_stm8l.o
endif

ifeq ($(CONFIG_CPU_CH32F20X),y)
	obj-$(CONFIG_DRIVER_I2C1) += ch32f20x_i2c1.o
	obj-$(CONFIG_DRIVER_I2C2) += ch32f20x_i2c2.o
endif

ifeq ($(CONFIG_CPU_CVM0146),y)
	obj-$(CONFIG_DRIVER_I2C0) += i2c0_cvm0146.o
endif

obj-$(CONFIG_I2C_SOFT) += i2c_soft.o

#i2c chips
obj-$(CONFIG_DRIVER_M24LR04E) += m24lr04e.o
obj-$(CONFIG_DRIVER_AT24CXX)  += eeprom.o
obj-$(CONFIG_DRIVER_MCP23017) += mcp23017.o
obj-$(CONFIG_DRIVER_PCA955X)  += pca955x.o
obj-$(CONFIG_DRIVER_PCA9545)  += pca9545.o
obj-$(CONFIG_DRIVER_LTR381)   += ltr381.o
