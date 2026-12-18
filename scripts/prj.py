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
	print("ldf test.ewp --image_file $PROJ_DIR$\oid_ps.bmp.bin,image_main_window,.text,4")

def do_cfg(fname):
	root_dir = os.path.join(top_dir, "configs/")
	path_dst = os.path.join(top_dir, ".config")
	path_env = os.path.join(top_dir, "make.env")
	path_src = bio.file_search_by_name_recursive(fname, root_dir)
	if path_src:
		shutil.copyfile(path_src, path_dst)
		with open(path_env, 'w') as file:
			path_src = os.path.relpath(path_src, top_dir)
			line = "AUTOCONFIG_FILE = %s\n" % path_src
			file.write(line)

def iar_check(fname):
	_, ext = os.path.splitext(fname)
	return ext.lower() in [".ewp"]

def uv5_check(fname):
	_, ext = os.path.splitext(fname)
	return ext.lower() in [".uvprojx"]

cmd_list = {
	"cfg": do_cfg,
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

	from copy import copy
	import traceback
	from termcolor import cprint
	try:
		argv = copy(sys.argv)
		process_cmd(argv)
	except Exception as e:
		for arg in sys.argv:
			cprint("# %s" % arg, 'blue')
		estack = traceback.format_exc()
		cprint(estack, 'red')

