#!/usr/bin/python
#This file is used by bldc project to modify iar project file(*.ewp) according to the 'make xconfig' result
#miaofng@2010 initial version
#

import os, sys
import shutil
import bio
from lxml import etree
from iar import cmd_list as iar_cmd_list
from uv5 import cmd_list as uv5_cmd_list
from src import cmd_list as src_cmd_list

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
	# A new preset needs a new header, even if xconfig is cancelled.
	header = os.path.join(top_dir, "autoconfig.h")
	if os.path.isfile(header):
		os.remove(header)
	shutil.copyfile(path_src, path_dst)
	with open(path_env, 'w') as file:
		path = os.path.relpath(path_src, top_dir).replace("\\", "/")
		file.write("AUTOCONFIG_FILE = %s\n" % path)

def check_config(fname):
	# Make 和 C 编译器必须选中同一组模块。
	queue_sizes = ("CONFIG_CANIF_RX_QUEUE_SIZE", "CONFIG_CANIF_TX_QUEUE_SIZE")
	settings = {}
	duplicate = set()
	enabled = set()
	with open(fname, encoding="utf-8") as config:
		for line in config:
			name, sep, value = line.strip().partition("=")
			if not sep or not name.startswith("CONFIG_"):
				continue
			if name in settings:
				duplicate.add(name)
			settings[name] = value
			if value in ("y", "1"):
				enabled.add(name)

	header_values = {}
	defined = set()
	with open("autoconfig.h", encoding="utf-8") as header:
		for line in header:
			fields = line.split()
			if len(fields) >= 3 and fields[0] == "#define":
				header_values[fields[1]] = fields[2]
				if fields[2] == "1":
					defined.add(fields[1])

	module_prefixes = ("CONFIG_CPU_", "CONFIG_TASK_", "CONFIG_DRIVER_", "CONFIG_LIB_")
	features = {"CONFIG_CANIF", "CONFIG_DBC", "CONFIG_EVB_RTE", "CONFIG_ISOTP",
	            "CONFIG_UDS", "CONFIG_FLASH_NVM", "CONFIG_ADC_SCOPE", "CONFIG_DBC_BENCH"}
	for key in sorted(enabled ^ defined):
		if key.startswith(module_prefixes) or "CMD" in key or key in features:
			raise ValueError("Configuration mismatch: " + key)

	if "CONFIG_TASK_CVM0146_EVB" not in enabled:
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
			value = settings.get(name, "")
			if not value.isascii() or not value.isdecimal():
				raise ValueError("Expected a positive decimal EVB queue size: " + name)
			if int(value) < 1 or value.startswith("0"):
				raise ValueError("Expected a positive decimal EVB queue size: " + name)
			if header_values.get(name) != value:
				raise ValueError("Configuration mismatch: " + name)
	if "CONFIG_DBC" in enabled and "CONFIG_DRIVER_CAN1" not in enabled:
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
}

if __name__ == '__main__':
	def process_cmd(argv):
		assert len(argv) >= 2, "para subcmd not exist"
		#auto detect project type, iar or keil or ....
		xxx_cmd_list = {}
		"""prj.py add test.ewp M obj0 obj1 ..."""
		fname = argv[2]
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
