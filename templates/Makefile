ifeq ($(CONFIG_CPU_STM8L),y)
	PRJ_DIR = $(TMPL_DIR)/stm8l-$(TOOLCHAIN)
endif

ifeq ($(CONFIG_CPU_STM32F10X),y)
	PRJ_DIR = $(TMPL_DIR)/stm32f10x-$(TOOLCHAIN)
endif

ifeq ($(CONFIG_CPU_STM32G0XX),y)
	ifeq ($(CONFIG_STM32G030xx),y)
		PRJ_DIR = $(TMPL_DIR)/stm32g030-$(TOOLCHAIN)
	else ifeq ($(CONFIG_STM32G0B1xx),y)
		PRJ_DIR = $(TMPL_DIR)/stm32g0b1-$(TOOLCHAIN)
	else
		PRJ_DIR = $(TMPL_DIR)/stm32g0xx-$(TOOLCHAIN)
	endif
endif

ifeq ($(CONFIG_CPU_N32G032X),y)
	PRJ_DIR = $(TMPL_DIR)/n32g032x-$(TOOLCHAIN)
endif

ifeq ($(CONFIG_CPU_STM32L4XX),y)
	PRJ_DIR = $(TMPL_DIR)/stm32l4xx-$(TOOLCHAIN)
endif

ifeq ($(CONFIG_CPU_HC32F030),y)
	PRJ_DIR = $(TMPL_DIR)/hc32f030-$(TOOLCHAIN)
endif

ifeq ($(CONFIG_CPU_HC32L13X),y)
	PRJ_DIR = $(TMPL_DIR)/hc32l13x-$(TOOLCHAIN)
endif

ifeq ($(CONFIG_CPU_HC32F460),y)
	PRJ_DIR = $(TMPL_DIR)/hc32f460-$(TOOLCHAIN)
endif

ifeq ($(CONFIG_CPU_CH579),y)
	PRJ_DIR = $(TMPL_DIR)/ch579-$(TOOLCHAIN)
endif

ifeq ($(CONFIG_CPU_CH32F20X),y)
	ifeq ($(CONFIG_CPU_CH32F207),y)
		PRJ_DIR = $(TMPL_DIR)/ch32f207-$(TOOLCHAIN)
	else
		PRJ_DIR = $(TMPL_DIR)/ch32f20x-$(TOOLCHAIN)
	endif
endif

ifeq ($(CONFIG_CPU_CM32M10X),y)
	PRJ_DIR = $(TMPL_DIR)/cm32m10x-$(TOOLCHAIN)
endif

ifeq ($(CONFIG_CPU_CVM0146),y)
	PRJ_DIR = $(TMPL_DIR)/cvm0146-$(TOOLCHAIN)
endif

prj_cfg_iar:
	$(PRJ_TOOL) set $(BLD_EWP) '$(CONFIG_BOARD_NAME).out' \
		"//option/name[text()='IlinkOutputFile']/../state"

	#modify iar output file format
ifeq ($(CONFIG_TARGET_BIN),y)
	$(PRJ_TOOL) set $(BLD_EWP) '3' \
		"//option/name[text()='OOCOutputFormat']/../state"
endif
ifeq ($(CONFIG_TARGET_HEX),y)
	$(PRJ_TOOL) set $(BLD_EWP) '1' \
		"//option/name[text()='OOCOutputFormat']/../state"
endif
	$(PRJ_TOOL) set $(BLD_EWP) '$(OUT_FILE)' \
		"//option/name[text()='OOCOutputFile']/../state"

	#modify icf path
	$(PRJ_TOOL) set $(BLD_EWP) '$$PROJ_DIR$$/ulp8.icf' \
		"//option/name[text()='IlinkIcfFile']/../state"
	$(PRJ_TOOL) set $(BLD_EWP) '1' \
		"//option/name[text()='IlinkIcfOverride']/../state"

ifeq ($(CONFIG_CPU_STM8L),y)
	$(PRJ_TOOL) set $(BLD_EWP) "STM8L052C6	STM8L052C6" \
		"//option/name[text()='GenDeviceSelectMenu']/../state"
	$(PRJ_TOOL) set $(BLD_EWP) "0x$(CONFIG_STACK_SIZE)" \
		"//option/name[text()='GenStackSize']/../state"
	$(PRJ_TOOL) set $(BLD_EWP) "0x$(CONFIG_HEAP_SIZE)" \
		"//option/name[text()='GenHeapSize']/../state"
endif

prj_cfg_uv5:
ifeq ($(CONFIG_CPU_CVM0146),y)
	$(PRJ_TOOL) set $(BLD_EWP) '--predefine=-D__stack_size__=0x$(CONFIG_STACK_SIZE) --predefine=-D__heap_size__=0x$(CONFIG_HEAP_SIZE)' "//LDads/Misc"
endif
	$(PRJ_TOOL) set $(BLD_EWP) '$(CONFIG_BOARD_NAME)' \
		"//Target/TargetName"
	$(PRJ_TOOL) set $(BLD_EWP) '$(CONFIG_BOARD_NAME)' \
		"//targetInfos/targetInfo/@name"
	$(PRJ_TOOL) set $(BLD_EWP) '$(OUT_TITLE)' \
		"//TargetCommonOption/OutputName"
	$(PRJ_TOOL) set $(BLD_EWP) '.\obj\' \
		"//TargetCommonOption/OutputDirectory"
	$(PRJ_TOOL) set $(BLD_EWP) '1' \
		"//TargetArmAds/Cads/uC99"
	$(PRJ_TOOL) set $(BLD_EWP) '1' \
		"//TargetArmAds/Cads/uGnu"
