inc-y               += include/pt-1.4/
obj-y				+= cpu/
obj-y				+= drivers/
obj-y				+= lib/
obj-y				+= tasks/

#please call these macros in startup.S
ifeq ($(CONFIG_UV5),y)
	def-y += STACK_SIZE=0x$(CONFIG_STACK_SIZE)
	def-y += HEAP_SIZE=0x$(CONFIG_HEAP_SIZE)
endif
