inc-y += ./
obj-y += ethernetif.o
obj-y += lwip_lib.o
obj-y += sys_arch.o

#echo server
obj-$(CONFIG_NET_ECHO)   += net_app_echo_tcp.o
obj-$(CONFIG_NET_ECHO)   += net_app_echo_udp.o

ifeq ($(CONFIG_CONSOLE_NET),y)
	obj-y += net_console.o
	obj-y += udp_console.o
endif
