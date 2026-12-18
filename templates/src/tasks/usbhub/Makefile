
ifeq ($(CONFIG_BOARD_ERP),3795)
	obj-$(CONFIG_TASK_PDTRAP) += pdtrap/pdtrap.o
	obj-$(CONFIG_TASK_PDTRAP) += pdtrap/pdtrap_bsp_3795.o
else
	obj-$(CONFIG_TASK_PDTRAP) += pdtrap/pdtrap.o
	obj-$(CONFIG_TASK_PDTRAP) += pdtrap/pdtrap_bsp.o
	obj-$(CONFIG_TASK_PDTRAP) += pdtrap/pdtrap_can.o
endif

#pdplc
obj-$(CONFIG_TASK_PDPLC) += pdplc.o
obj-$(CONFIG_TASK_PDPLC) += pdplc_bsp.o
obj-$(CONFIG_TASK_PDPLC) += pdplc_iox.o
obj-$(CONFIG_TASK_PDPLC) += pdplc_pwr.o

obj-$(CONFIG_TASK_PDPLC_AUX) += pdplc_aux.o
obj-$(CONFIG_TASK_PDPLC_AUX) += pdplc_aux_bsp.o

#pdsig
obj-$(CONFIG_TASK_PDSIG) += pdsig.o
obj-$(CONFIG_TASK_PDSIG) += pdsig_bsp.o
obj-$(CONFIG_TASK_PDSIG) += pdsig_iox.o
obj-$(CONFIG_TASK_PDSIG) += pduut.o

#pdiox
obj-$(CONFIG_TASK_PDIOX) += pdiox.o
ifeq ($(CONFIG_BOARD_ERP),3843)
	obj-$(CONFIG_TASK_PDIOX) += pdiox_bsp_3843.o
else
	obj-$(CONFIG_TASK_PDIOX) += pdiox_bsp.o
endif
