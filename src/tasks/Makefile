obj-$(CONFIG_TASK_HPOS) += hpos/
obj-$(CONFIG_TASK_IRT)  += irt/
obj-$(CONFIG_TASK_HVT)  += hvt/
obj-$(CONFIG_TASK_BCM)  += bcm/
obj-$(CONFIG_TASK_USBHUB)  += usbhub/
obj-$(CONFIG_TASK_CPD)  += cpd/

#ispnet
obj-$(CONFIG_TASK_ISPNET) += ispnet/

#misc
obj-$(CONFIG_TASK_TEST) += test.o
obj-$(CONFIG_TASK_NCL103) += nucleo_stm32f103rb.o
obj-$(CONFIG_TASK_KVM) += kvm.o

obj-$(CONFIG_TASK_CVM0146_EVB) += cvm0146_evb.o cvm0146_evb_cfg.o
ifeq ($(CONFIG_TASK_CVM0146_EVB),y)
	obj-$(CONFIG_CANIF) += canif_cfg.o
ifeq ($(CONFIG_DBC),y)
	obj-$(CONFIG_EVB_RTE) += evb_load_requests.o bcm_lamp.o
endif
endif
