inc-y += arm/arm-v7m/common/include/
obj-y += arm/arm-v7m/common/tos_cpu.o
#obj-y += arm/arm-v7m/common/tos_fault.o

ifeq ($(CONFIG_UV5),y)
	inc-y += arm/arm-v7m/cortex-m3/armcc/
	obj-y += arm/arm-v7m/cortex-m3/armcc/port_c.o
	obj-y += arm/arm-v7m/cortex-m3/armcc/port_s.o
endif
