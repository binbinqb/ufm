# Active target project. Historical templates remain as reference files.
ifeq ($(CONFIG_CPU_CVM0146)$(CONFIG_UV5),yy)
	PRJ_DIR = $(TMPL_DIR)/cvm0146-uv5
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
