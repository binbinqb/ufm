#!/usr/bin/python
#This file is used by bldc project to modify iar project file(*.ewp) according to the 'make xconfig' result
#miaofng@2010 initial version
#

import os, sys
import shutil
import re
from pathlib import Path
import bio
from lxml import etree
from iar import cmd_list as iar_cmd_list
from uv5 import cmd_list as uv5_cmd_list
from src import cmd_list as src_cmd_list
from platform_config import (check_platform, check_header_platform, check_keil_target,
                             read_config, read_header, check_clock_config, check_header_clock)

top_dir = os.getcwd()

def usage():
	print("usage:")
	print("cfg xxx.config")
	print("iar test.ewp")
	print("uv5 test.ewp")
	print("clr test.ewp")
	print("inc test.ewp src/include/")
	print("add test.ewp src/lib/ iar/ motor/ shell/ sys/ ...")
	print(r"ldf test.ewp --image_file $PROJ_DIR$\oid_ps.bmp.bin,image_main_window,.text,4")

def do_cfg(fname):
	root_dir = os.path.join(top_dir, "configs/")
	path_dst = os.path.join(top_dir, ".config")
	path_env = os.path.join(top_dir, "make.env")
	path_src = bio.file_search_by_name_recursive(fname, root_dir)
	settings, duplicates = read_config(path_src)
	check_platform(settings, duplicates)
	check_clock_config(settings, duplicates)
	# A new preset needs a new header, even if xconfig is cancelled.
	header = os.path.join(top_dir, "autoconfig.h")
	if os.path.isfile(header):
		os.remove(header)
	shutil.copyfile(path_src, path_dst)
	with open(path_env, 'w') as file:
		path = os.path.relpath(path_src, top_dir).replace("\\", "/")
		file.write("AUTOCONFIG_FILE = %s\n" % path)

def read_make_env():
	path = Path("make.env")
	if not path.exists():
		return None
	raw_lines = path.read_text(encoding="utf-8").splitlines()
	if any(line.rstrip().endswith("\\") for line in raw_lines):
		raise ValueError("make.env does not support line continuation")
	lines = [line for line in raw_lines
	         if line.strip() and not line.lstrip().startswith("#")]
	if len(lines) != 1:
		raise ValueError("make.env only supports AUTOCONFIG_FILE")
	match = re.fullmatch(r"[ \t]*AUTOCONFIG_FILE[ \t]*=[ \t]*(.+)", lines[0])
	if not match or any(ch in match.group(1) for ch in "$#\\"):
		raise ValueError("make.env only supports AUTOCONFIG_FILE")
	return match.group(1).strip()


def save_config(fname):
	# xconfig calls this only after an explicit successful Save.
	check_config(fname)
	path = read_make_env()
	if not path:
		return
	preset = Path(path).resolve()
	if not preset.is_relative_to(Path("configs").resolve()) or not preset.is_file():
		raise ValueError("Expected an existing preset under configs/")
	settings, duplicates = read_config(preset)
	check_platform(settings, duplicates)
	check_clock_config(settings, duplicates)
	shutil.copyfile(fname, preset)


def check_target(fname):
	check_keil_target(etree.parse(fname))


def read_build_switches():
	# 只读开关名称，不执行 Kconfig 的条件。未选中的驱动也要校验。
	root = Path(__file__).resolve().parents[1]
	pending = [root / "src/Kconfig"]
	visited = set()
	switches = set()
	while pending:
		path = pending.pop()
		if path in visited:
			continue
		visited.add(path)

		# 旧版 tkconfig 的 choice 用反斜杠把多个选项连成一行。
		text = path.read_text(encoding="utf-8").replace("\\\n", " ")
		for line in text.splitlines():
			fields = line.split()
			if not fields:
				continue
			kind = fields[0]
			if kind == "source":
				pending.append(root / fields[1])
			elif kind in ("bool", "define_bool", "choice"):
				switches.update(re.findall(r"\bCONFIG_\w+", line))
	return switches


# Retired switches can still occur in manually edited configs and stale headers.
UNSUPPORTED_BACKENDS = {
	"CONFIG_CONSOLE_NET",
	"CONFIG_CUSTOM_DISPLAY",
	"CONFIG_DRIVER_DAC0",
	"CONFIG_DRIVER_M24LR04E",
	"CONFIG_DRIVER_MAC",
	"CONFIG_DRIVER_MCP23017",
	"CONFIG_DRIVER_PWM_CMD",
	"CONFIG_DRIVER_RTC",
	"CONFIG_DRIVER_UCPD1",
	"CONFIG_DRIVER_UCPD2",
	"CONFIG_LCD_1602",
	"CONFIG_LCD_ILI9161",
	"CONFIG_LCD_ILI932X",
	"CONFIG_LCD_JHD204A",
	"CONFIG_LCD_S6B33",
	"CONFIG_LCD_SSD1289",
	"CONFIG_LIB_LWIP",
	"CONFIG_RTOS_TOS",
	"CONFIG_WITH_RTOS",
}


def check_config(fname):
	# Make 和 C 编译器必须选中同一组模块。
	queue_sizes = ("CONFIG_CANIF_RX_QUEUE_SIZE", "CONFIG_CANIF_TX_QUEUE_SIZE")
	settings, duplicate = read_config(fname)
	task = check_platform(settings, duplicate)
	check_clock_config(settings, duplicate)
	read_make_env()
	enabled = {key for key, value in settings.items() if value.rstrip() in ("y", "1")}
	for key in sorted(enabled):
		if re.fullmatch(r"CONFIG_(DRIVER_(UART|SPI|I2C|PWM)|CONSOLE_UART)[0-9]+", key):
			if key not in ("CONFIG_DRIVER_UART2", "CONFIG_CONSOLE_UART2", "CONFIG_DRIVER_SPI1",
			               "CONFIG_DRIVER_I2C0", "CONFIG_DRIVER_PWM2"):
				raise ValueError("No CVM0146 backend for " + key)

	header_values, header_duplicates = read_header("autoconfig.h")
	check_header_platform(header_values, header_duplicates, task)
	check_header_clock(header_values, header_duplicates, settings)
	if "CONFIG_DRIVER_UART2" in enabled:
		name = "CONFIG_UART2_TXFIFO_SZ"
		value = settings.get(name, "").strip()
		if not re.fullmatch(r"0|[1-9][0-9]*", value) or value == "1":
			raise ValueError(name + " requires 0 or at least 2 slots")
		if name in duplicate or name in header_duplicates:
			raise ValueError("Duplicate UART setting: " + name)
		if header_values.get(name) not in (value, "(" + value + ")"):
			raise ValueError("Configuration mismatch: " + name)
	defined = {key for key, value in header_values.items() if value == "1"}

	for key in sorted(UNSUPPORTED_BACKENDS):
		if settings.get(key, "n") != "n" or key in header_values:
			raise ValueError("No CVM0146 backend for " + key)

	module_prefixes = ("CONFIG_CPU_", "CONFIG_TASK_", "CONFIG_DRIVER_", "CONFIG_LIB_")
	features = {"CONFIG_CANIF", "CONFIG_DBC", "CONFIG_EVB_RTE", "CONFIG_ISOTP",
	            "CONFIG_UDS", "CONFIG_FLASH_NVM", "CONFIG_ADC_SCOPE", "CONFIG_DBC_BENCH",
	            "CONFIG_EVB_BODY_DEMO_COLD_PROBE", "CONFIG_EVB_BODY_DEMO_NM_PROBE"}
	# Make 用 y 选源，cfgc.py 把 y 写成 1，关闭时不生成宏。
	evb_task = "CONFIG_TASK_CVM0146_EVB"
	lamp_task = "CONFIG_TASK_TURN_LAMP"
	body_task = "CONFIG_TASK_EVB_BODY_DEMO"
	cold_probe = "CONFIG_EVB_BODY_DEMO_COLD_PROBE"
	nm_probe = "CONFIG_EVB_BODY_DEMO_NM_PROBE"
	if nm_probe in enabled:
		if body_task not in enabled or cold_probe in enabled:
			raise ValueError(nm_probe + " requires Body Demo without COLD_PROBE")
	if cold_probe in enabled and body_task not in enabled:
		raise ValueError(cold_probe + " requires EVB Body Demo")
	if "CONFIG_DRIVER_RST" in enabled and cold_probe not in enabled:
		raise ValueError("CONFIG_DRIVER_RST requires EVB Body Demo cold probe")
	# Refuse to export while generated files are being replaced or need recovery.
	generated = {evb_task: "src/tasks/cvm0146_evb/generated",
	             lamp_task: "project/turn_lamp/generated",
	             body_task: "project/evb_body_demo/generated"}
	if task in generated:
		marker = Path(generated[task]) / ".can-dbc-transaction"
		if os.path.lexists(marker):
			raise ValueError("DBC output batch active or incomplete: " + str(marker))
		build_switches = read_build_switches()
		build_switches.update(key for key in set(settings) | set(header_values)
		                      if key.startswith(("CONFIG_DRIVER_", "CONFIG_LIB_")))
		for key in sorted(build_switches):
			value = settings.get(key, "n")
			if value not in ("y", "n"):
				raise ValueError("Expected y or n for EVB build switch: " + key)
			expected = None
			if value == "y":
				expected = "1"
			if key in header_duplicates or header_values.get(key) != expected:
				raise ValueError("Configuration mismatch: " + key)

	for key in sorted(enabled ^ defined):
		if key.startswith(module_prefixes) or "CMD" in key or key in features:
			raise ValueError("Configuration mismatch: " + key)

	if lamp_task in enabled:
		tasks = [key for key in enabled if key.startswith("CONFIG_TASK_")]
		if len(tasks) != 1 or duplicate:
			raise ValueError("Turn lamp needs one task and no duplicate keys")
		for key in ("CPU_CVM0146", "DRIVER_GPIO", "DRIVER_ADC0", "DRIVER_ADC1",
		            "ADC0_DMA", "ADC1_DMA", "DRIVER_CAN0", "CANIF", "DBC"):
			if "CONFIG_" + key not in enabled:
				raise ValueError("Turn lamp requires CONFIG_" + key)
		for key in enabled:
			if key.startswith("CONFIG_EVB_") or key in ("CONFIG_DBC_BENCH", "CONFIG_UDS", "CONFIG_ISOTP"):
				raise ValueError("Turn lamp does not support " + key)
		for name in ("Makefile", "dbc_generated_can0.c", "dbc_generated_can0.h",
		             "dbc_binding_can0.c", "dbc_binding_can0.h", "dbc_bindings.c", "dbc_bindings.h",
		             "comm_signals.c", "comm_signals.h", "rte_comm.c", "rte_comm.h",
		             "rte/Makefile", "rte/app_signals.c", "rte/app_signals.h",
		             "rte/rte_types.h", "rte/rte_internal.h"):
			path = Path("project/turn_lamp/generated") / name
			if not path.is_file():
				raise ValueError("Missing turn lamp file: " + str(path))
	elif body_task in enabled:
		tasks = [key for key in enabled if key.startswith("CONFIG_TASK_")]
		if len(tasks) != 1 or duplicate:
			raise ValueError("EVB Body Demo needs one task and no duplicate keys")
		for key in ("CPU_CVM0146", "DRIVER_GPIO", "DRIVER_ADC0", "DRIVER_ADC1",
		            "ADC0_DMA", "ADC1_DMA", "DRIVER_PWM2", "DRIVER_CAN0",
		            "DRIVER_CAN1", "CANIF", "DBC", "SYS_TIMER"):
			if "CONFIG_" + key not in enabled:
				raise ValueError("EVB Body Demo requires CONFIG_" + key)
		if cold_probe in enabled:
			for key in ("CONFIG_CAN_MANAGED", "CONFIG_DRIVER_CONSOLE",
			            "CONFIG_CONSOLE_UART2", "CONFIG_DRIVER_UART2", "CONFIG_IAR_REDIRECT",
			            "CONFIG_DRIVER_RST"):
				if key not in enabled:
					raise ValueError("EVB Body Demo cold probe requires " + key)
			# Keep the approved Demo watchdog interval, including its C-side value.
			if (settings.get("CONFIG_IWDG_INTERVAL") != "4000"
			        or header_values.get("CONFIG_IWDG_INTERVAL") not in ("4000", "(4000)")):
				raise ValueError("EVB Body Demo cold probe requires CONFIG_IWDG_INTERVAL=4000")
			# Only the independent probe can add this UART2 console, never
			# a second console or a storage/command/extra-driver workload.
			probe_drivers = {
				"CONFIG_DRIVER_GPIO", "CONFIG_DRIVER_ADC0", "CONFIG_DRIVER_ADC1",
				"CONFIG_DRIVER_PWM2", "CONFIG_DRIVER_CAN0", "CONFIG_DRIVER_CAN1",
				"CONFIG_DRIVER_CONSOLE", "CONFIG_DRIVER_UART2", "CONFIG_DRIVER_RST"
			}
			for key in sorted(enabled):
				if key.startswith("CONFIG_DRIVER_") and key not in probe_drivers:
					raise ValueError("EVB Body Demo cold probe does not support " + key)
				# All console switches except UART2 are disallowed;
				# the numeric baud setting is not a boolean build switch.
				if key.startswith("CONFIG_CONSOLE_") and key != "CONFIG_CONSOLE_BAUD":
					if key != "CONFIG_CONSOLE_UART2":
						raise ValueError("EVB Body Demo cold probe does not support " + key)
				if key.startswith("CONFIG_LIB_") or "CMD" in key:
					raise ValueError("EVB Body Demo cold probe does not support " + key)
				if key in ("CONFIG_SYS_LOWPOWER", "CONFIG_WITH_RTOS", "CONFIG_FLASH_NVM"):
					raise ValueError("EVB Body Demo cold probe does not support " + key)
		for key in enabled:
			if key in (cold_probe, nm_probe):
				continue
			if key.startswith("CONFIG_EVB_") or key in (
			        "CONFIG_DBC_BENCH", "CONFIG_UDS", "CONFIG_ISOTP",
			        "CONFIG_DRIVER_CAN2", "CONFIG_DRIVER_CAN3",
			        "CONFIG_DRIVER_FLASH", "CONFIG_FLASH_NVM",
			        "CONFIG_UART_WITH_LIN", "CONFIG_UART_CMD_WITH_LIN", "CONFIG_LIB_SHELL"):
				raise ValueError("EVB Body Demo does not support " + key)
		for name in ("Makefile", "dbc_generated_can0.c", "dbc_generated_can0.h",
		             "dbc_binding_can0.c", "dbc_binding_can0.h",
		             "dbc_generated_can1.c", "dbc_generated_can1.h",
		             "dbc_binding_can1.c", "dbc_binding_can1.h",
		             "dbc_bindings.c", "dbc_bindings.h", "comm_signals.c",
		             "comm_signals.h", "rte_comm.c", "rte_comm.h",
		             "rte/Makefile", "rte/app_signals.c", "rte/app_signals.h",
		             "rte/rte_types.h", "rte/rte_internal.h"):
			path = Path("project/evb_body_demo/generated") / name
			if not path.is_file():
				raise ValueError("Missing EVB Body Demo generated file: " + str(path))
	elif evb_task not in enabled:
		if enabled.intersection({"CONFIG_EVB_RTE", "CONFIG_DBC_BENCH"}):
			raise ValueError("EVB matrix and Bench commands require the EVB product")
		return

	if duplicate:
		raise ValueError("Duplicate EVB configuration: " + ", ".join(sorted(duplicate)))
	if "CONFIG_CPU_CVM0146" not in enabled or "CONFIG_DRIVER_GPIO" not in enabled:
		raise ValueError("EVB requires CVM0146 and GPIO")
	if "CONFIG_EVB_RTE" in enabled:
		if "CONFIG_DBC" not in enabled:
			raise ValueError("EVB RTE requires DBC")
		if "CONFIG_DBC_BENCH" in enabled:
			raise ValueError("EVB RTE and Bench commands are mutually exclusive")
	if "CONFIG_CANIF" not in enabled and enabled.intersection({"CONFIG_DBC", "CONFIG_ISOTP"}):
		raise ValueError("EVB communication requires CanIf")
	if "CONFIG_UDS" in enabled and "CONFIG_ISOTP" not in enabled:
		raise ValueError("UDS requires ISO-TP")
	if "CONFIG_CANIF" in enabled:
		if "CONFIG_DRIVER_CAN0" not in enabled:
			raise ValueError("EVB CanIf requires CAN0")
		for name in queue_sizes:
			value = settings.get(name, "").rstrip()
			if not value.isascii() or not value.isdecimal():
				raise ValueError("Expected a positive decimal EVB queue size: " + name)
			if int(value) < 1 or value.startswith("0"):
				raise ValueError("Expected a positive decimal EVB queue size: " + name)
			# Tk emits a parenthesized decimal; cfgc emits a bare decimal.
			if header_values.get(name) not in (value, "(" + value + ")"):
				raise ValueError("Configuration mismatch: " + name)
	if evb_task in enabled and "CONFIG_DBC" in enabled and "CONFIG_DRIVER_CAN1" not in enabled:
		raise ValueError("EVB DBC requires CAN1")

def iar_check(fname):
	_, ext = os.path.splitext(fname)
	return ext.lower() in [".ewp"]

def uv5_check(fname):
	_, ext = os.path.splitext(fname)
	return ext.lower() in [".uvprojx"]

cmd_list = {
	"cfg": do_cfg,
	"check": check_config,
	"save-config": save_config,
	"check-target": check_target,
}

if __name__ == '__main__':
	def process_cmd(argv):
		assert len(argv) >= 2, "para subcmd not exist"
		#auto detect project type, iar or keil or ....
		xxx_cmd_list = {}
		"""prj.py add test.ewp M obj0 obj1 ..."""
		fname = argv[2]
		if argv[1] in cmd_list:
			cmd_list[argv[1]](*argv[2:])
			return
		if iar_check(fname):
			xxx_cmd_list = iar_cmd_list
		if uv5_check(fname):
			xxx_cmd_list = uv5_cmd_list
		if fname in ["export-src"]:
			xxx_cmd_list = src_cmd_list

		subcmd = argv[1]
		if subcmd in xxx_cmd_list:
			del(argv[0:3])
			cmd_func = xxx_cmd_list[subcmd]

			if fname in ["export-src"]:
				cmd_func(None, *argv)
			else:
				parser = etree.XMLParser(remove_blank_text=True)
				xml = etree.parse(fname, parser)
				cmd_func(xml, *argv)
				if subcmd not in ["get"]:
					"""
					for node in xml.iter():
						if node.text == None:
							node.text = ""
					"""
					xml.write(fname, pretty_print=True, xml_declaration=True, encoding="utf-8")

		else:
			assert subcmd in cmd_list, "unsupported subcmd '%s'!" % subcmd
			del(argv[0:2])
			cmd_func = cmd_list[subcmd]
			cmd_func(*argv)

	process_cmd(sys.argv.copy())
