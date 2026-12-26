TOP_DIR ?= $(CURDIR)
TARGET ?= PRJ
AUTOCONFIG_FILE ?= ""
AUTOCONFIG_HEAD_FILE = $(TOP_DIR)/autoconfig.h
AUTOCONFIG_MAKE_FILE = $(TOP_DIR)/.config
PYTHON ?= python3
PRJ_TOOL = $(PYTHON) $(TOP_DIR)/scripts/prj.py
ERP_TOOL = $(TOP_DIR)/scripts/erp.py
ENV_FILE = $(TOP_DIR)/make.env
M ?= src/

BLD_DIR = $(TOP_DIR)/build
BLD_EWP ?= $(BLD_DIR)/Project.ewp
BLD_ICF = $(BLD_DIR)/ulp8.icf

TMPL_DIR = $(TOP_DIR)/templates
#OUT_DIR = $(BLD_DIR)/Debug/Exe

all:prj

# Internal project-generation targets are used by recursive Make only.
ifeq ($(MAKELEVEL),0)
  ifneq ($(filter prj_add prj_copy prj_clr prj_cfg prj_cfg_iar prj_cfg_uv5 prj_inc cfg_stack,$(MAKECMDGOALS)),)
    $(error Internal project target; use make prj or make export)
  endif
endif

# Check paths before any optional include and again before generation.
ifneq ($(abspath $(TOP_DIR)),$(abspath $(CURDIR)))
  $(error TOP_DIR must be the current project directory)
endif
ifneq ($(abspath $(AUTOCONFIG_MAKE_FILE)),$(abspath .config))
  $(error AUTOCONFIG_MAKE_FILE must be .config)
endif
ifneq ($(abspath $(AUTOCONFIG_HEAD_FILE)),$(abspath autoconfig.h))
  $(error AUTOCONFIG_HEAD_FILE must be autoconfig.h)
endif
ifneq ($(abspath $(ENV_FILE)),$(abspath make.env))
  $(error ENV_FILE must be make.env)
endif

# Reject external compiler definitions before an included += can hide their origin.
ifneq ($(filter command environment,$(origin def-y)),)
  $(error Unsupported external compiler definitions: def-y)
endif

#create project file according to the result of 'make xconfig'
-include $(AUTOCONFIG_MAKE_FILE)
-include $(ENV_FILE)
include src/product.mk
-include $(M)Makefile
-include $(TMPL_DIR)/Makefile

# The validated configuration and the Make inputs must be the same files.
ifneq ($(abspath $(TOP_DIR)),$(abspath $(CURDIR)))
  $(error TOP_DIR must be the current project directory)
endif
ifneq ($(abspath $(AUTOCONFIG_MAKE_FILE)),$(abspath .config))
  $(error AUTOCONFIG_MAKE_FILE must be .config)
endif
ifneq ($(abspath $(AUTOCONFIG_HEAD_FILE)),$(abspath autoconfig.h))
  $(error AUTOCONFIG_HEAD_FILE must be autoconfig.h)
endif
ifneq ($(abspath $(ENV_FILE)),$(abspath make.env))
  $(error ENV_FILE must be make.env)
endif

ifeq ($(MAKELEVEL),0)
  ifneq ($(M),src/)
    $(error M is an internal recursive project parameter)
  endif
  ifneq ($(TARGET),PRJ)
    $(error TARGET is an internal recursive project parameter)
  endif
endif

platform_symbols := $(filter-out CONFIG_FILE,$(filter CONFIG_%,$(.VARIABLES)))
external_symbols := $(foreach symbol,$(platform_symbols),$(if $(filter command environment override,$(origin $(symbol))),$(symbol)))
ifneq ($(strip $(external_symbols)),)
  $(error Unsupported external build configuration: $(external_symbols))
endif

ifeq ($(CONFIG_IAR),y)
	TOOLCHAIN = iar
	BLD_EWP = $(BLD_DIR)/Project.ewp
	OUT_DIR = $(BLD_DIR)/`$(PRJ_TOOL) get $(BLD_EWP) "//option/name[text()='ExePath']/../state"`
endif

ifeq ($(CONFIG_UV5),y)
	TOOLCHAIN = uv5
	BLD_EWP = $(BLD_DIR)/project.uvprojx
	OUT_DIR = $(BLD_DIR)/obj/
endif

OUT_TITLE = $(CONFIG_BOARD_ERP)@$(CONFIG_BOARD_NAME)
ifeq ($(CONFIG_TARGET_HEX),y)
	OUT_FILE = $(OUT_TITLE).hex
endif

ifeq ($(CONFIG_TARGET_BIN),y)
	OUT_FILE = $(OUT_TITLE).bin
endif

ifeq ($(TARGET),SRC)
	BLD_EWP = export-src
endif

ifneq ($(abspath $(BLD_DIR)),$(abspath build))
  $(error BLD_DIR must be build)
endif
ifneq ($(abspath $(BLD_ICF)),$(abspath build/ulp8.icf))
  $(error BLD_ICF must be build/ulp8.icf)
endif
ifneq ($(abspath $(TMPL_DIR)),$(abspath templates))
  $(error TMPL_DIR must be templates)
endif
ifeq ($(TARGET),SRC)
  ifneq ($(BLD_EWP),export-src)
    $(error BLD_EWP must be export-src)
  endif
else
  ifeq ($(CONFIG_UV5),y)
    ifneq ($(abspath $(BLD_EWP)),$(abspath build/project.uvprojx))
      $(error BLD_EWP must be build/project.uvprojx)
    endif
  endif
endif

.NOTPARALLEL:
prj: detect_config prj_copy prj_clr prj_cfg prj_inc prj_add cfg_stack
	@echo "build scripts are ready!"

export: prj
	@rm -rf  $(TOP_DIR)/export-src
	@$(MAKE) prj TARGET=SRC
ifeq ($(CONFIG_CPU_CVM0146)$(CONFIG_UV5),yy)
	$(PRJ_TOOL) headers export-src src/include src/include/ulp/config.h
	$(PRJ_TOOL) headers export-src src/cpu/cvm0146/sdk
	@mkdir -p export-src/build/ulp
	@cp build/ulp/config.h export-src/build/ulp/
	@cp build/project.uvprojx build/CVM0146_flash.sct export-src/build/
	$(PYTHON) scripts/prebuild.py --export
	$(PRJ_TOOL) set export-src/build/project.uvprojx 0 "//BeforeMake/RunUserProg1"
else
	@cp -rfv $(TOP_DIR)/src/include $(TOP_DIR)/export-src/src/
	@cp -rfv $(TOP_DIR)/build $(TOP_DIR)/export-src/
endif

upload:
	@echo $(OUT_DIR)/$(OUT_FILE)
	@$(ERP_TOOL) $(OUT_DIR)/$(OUT_FILE) $(CONFIG_BOARD_ERP)

prj_copy:
ifeq ($(TARGET),PRJ)
	@mkdir -p $(BLD_DIR)
	@cp -rf $(PRJ_DIR)/* $(BLD_DIR)/
	@cd $(BLD_DIR) && if test ! Project.uvprojx -ef project.uvprojx; then mv -f Project.uvprojx project.uvprojx; fi
endif

prj_cfg:
	$(MAKE) prj_cfg_$(TOOLCHAIN)

prj_clr:
ifeq ($(TARGET),PRJ)
	@echo "" > $(BLD_ICF)
	$(PRJ_TOOL) clr $(BLD_EWP)
endif

prj_inc:
ifeq ($(CONFIG_CPU_CVM0146),y)
	mkdir -p $(BLD_DIR)/ulp
	cp $(AUTOCONFIG_HEAD_FILE) $(BLD_DIR)/ulp/config.h
	$(PRJ_TOOL) inc $(BLD_EWP) build/
endif
	#add header folders for include
	$(PRJ_TOOL) inc $(BLD_EWP) ./
	$(PRJ_TOOL) inc $(BLD_EWP) src/include/

prj_add:
ifeq ($(M)$(CONFIG_TASK_TURN_LAMP),src/y)
	@$(MAKE) -s M=project/turn_lamp/ prj_add
endif
ifeq ($(M)$(CONFIG_TASK_EVB_BODY_DEMO),src/y)
	@$(MAKE) -s M=project/evb_body_demo/ prj_add
endif
	@echo $@ M=$(M): obj-y = $(obj-y) inc-y = $(inc-y) def-y = $(def-y) icf-y = $(icf-y) bin-y = $(bin-y)
	@set -e; for dir in $(inc-y); do\
		if [ -d $(M)$$dir ];\
		then \
			$(PRJ_TOOL) inc $(BLD_EWP) $(M)$$dir; \
		fi \
	done
	@set -e; for macro in $(def-y); do\
		$(PRJ_TOOL) def $(BLD_EWP) $$macro; \
	done
	@$(PRJ_TOOL) add $(BLD_EWP) $(M) $(obj-y)
	@set -e; for dir in $(obj-y); do\
		if [ -d $(M)$$dir ];\
		then \
			cd $(TOP_DIR) && $(MAKE) -s M=$(M)$$dir $@; \
		fi \
	done

ifeq ($(TARGET),PRJ)
ifeq ($(CONFIG_IAR),y)
	@for icf in $(icf-y); do \
		echo "new icf file - " $(M)$$icf ...; \
		#cat $(M)$$icf; \
		cat $(M)$$icf >> $(BLD_ICF); \
		echo "\n" >> $(BLD_ICF); \
	done
endif
	@for bin in $(bin-y); do \
		if test -r "$(M)$$bin";\
		then \
			name=`echo $$bin | sed -e "s/\./_/g"`; \
			$(PRJ_TOOL) ldf $(BLD_EWP) --image_input "$$"PROJ_DIR"$$""/../.."/$(M)$$bin,$$name,.text,4; \
			$(PRJ_TOOL) ldf $(BLD_EWP) --keep $$name; \
		fi \
	done
endif

cfg_stack:
	#called when 'make' and after 'make xconfig'
ifeq ($(TARGET),PRJ)
ifeq ($(CONFIG_IAR),y)
	@if test -r $(BLD_ICF); then \
		echo "apply icf-y to $(BLD_ICF)"; \
		sed -i -r 's/\<symbol __ICFEDIT_size_cstack__.*;/symbol __ICFEDIT_size_cstack__ = 0x$(CONFIG_STACK_SIZE);/' $(BLD_ICF); \
		sed -i -r 's/\<symbol __ICFEDIT_size_heap__.*;/symbol __ICFEDIT_size_heap__   = 0x$(CONFIG_HEAP_SIZE);/' $(BLD_ICF); \
		sed -i -e "s/$$/\r/" $(BLD_ICF) #change LF to windows CRLF; \
	fi
endif
endif

#xconfig
TKSCRIPTS_DIR = $(TOP_DIR)/scripts/tkconfig
PARSER = tkparse.exe

export PARSER

config_help:
	@rm -rf config.help
	@echo "config.help generating ...";
	@echo "#auto generated, please do not edit me!!!" > config.help
	@cat `find src/ -name config.help` >>  config.help
	@echo "config.help is ready!";

xconfig: $(PARSER) config_help
	@echo "loading ... $(AUTOCONFIG_FILE)"
	@$(TKSCRIPTS_DIR)/$(PARSER) src/Kconfig > main.tk
	@cat $(TKSCRIPTS_DIR)/header.tk main.tk $(TKSCRIPTS_DIR)/tail.tk > lconfig.tk
	@chmod a+x lconfig.tk
	@rm -f .config.saved
	@printf '%s\n' 'source -encoding utf-8 lconfig.tk' > .lconfig-launch.tk
	@if test -r "/usr/bin/wish84.exe"; then /usr/bin/wish84.exe -f .lconfig-launch.tk; \
	else \
	  wish -f .lconfig-launch.tk; \
	fi || { rm -f .config.saved .lconfig-launch.tk; exit 1; }
	@rm -f .lconfig-launch.tk
	@if [ -f .config.saved ]; then \
		rm -f .config.saved; \
		$(PRJ_TOOL) check .config || exit 1; \
		$(MAKE) cfg_stack || exit 1; \
		$(PRJ_TOOL) save-config .config || exit 1; \
		unix2dos autoconfig.h; \
		echo "autoconfig.h is ready!"; \
	fi


$(PARSER):
	@$(MAKE) -s -C $(TKSCRIPTS_DIR) $@

xconfig_clean:
	@$(MAKE) -s -C $(TKSCRIPTS_DIR) clean
	@rm -rf .tmp main.tk lconfig.tk
	@rm -f .lconfig-launch.tk .config.saved

detect_config:
	@test -f "$(AUTOCONFIG_MAKE_FILE)" || exit 1
	@if [ -z $(wildcard $(AUTOCONFIG_HEAD_FILE)) ];\
	then \
		echo "System not configured!!!"; \
		echo "Please try: ";\
		echo "  make xconfig"; \
		echo "  make"; \
		echo ""; \
		exit 1; \
	fi
	@$(PRJ_TOOL) check .config
	@test "$(abspath $(PRJ_DIR))" = "$(abspath $(CURDIR)/templates/cvm0146-uv5)" || { echo "Expected CVM0146 UV5 template"; exit 1; }
	@test "$(TOOLCHAIN)" = uv5 || { echo "Expected UV5 toolchain"; exit 1; }
	@$(PRJ_TOOL) check-target $(PRJ_DIR)/Project.uvprojx
ifeq ($(PRJ_DIR),)
	@echo "Error: PRJ_DIR not been set!!!pls check templates/xxx ..."
	exit 1;
endif

unconfig:
	@rm -rf $(AUTOCONFIG_HEAD_FILE)
	@rm -rf $(AUTOCONFIG_MAKE_FILE)
	@rm -rf $(ENV_FILE)

clean: xconfig_clean
	@rm -rf $(BLD_DIR)/Debug
	@rm -rf $(BLD_DIR)/Release
	@rm -rf $(BLD_DIR)/settings
	@rm -rf $(BLD_DIR)/Project.dep

distclean: clean
	@rm -rf $(BLD_DIR)
	@rm -rf $(TOP_DIR)/export-src

%_config:
	$(PRJ_TOOL) cfg $*.config
	$(MAKE) xconfig

# "make src/drivers/time.c.debug"
# self debug src/drivers/time.c with gcc
%.c.debug:
	@echo compiling $(subst .debug,,$@) with gcc ...;
	@gcc -std=c99 -o $(notdir $(subst .c.debug,.exe,$@)) $(subst .debug,,$@) -iquote $(TOP_DIR) -iquote $(TOP_DIR)/src/include/ -iquote ./  -D __SELF_DEBUG=1
