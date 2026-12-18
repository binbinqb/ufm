#!/usr/bin/python
#This file is used by bldc project to modify iar project file(*.ewp) according to the 'make xconfig' result
#miaofng@2010 initial version
#

import os, sys
from lxml import etree
import shutil
import bio


#the same path viewed by different app
top_dir = bio.top_dir
src_dir = os.path.join(top_dir, "export-src")

def src_clr(iar):
	pass

def src_set(iar, value, xpath):
	pass

def src_get(iar, xpath):
	pass

#iar inc test.ewp src/include/
def src_inc(iar, folder):
	root_dir = os.path.join(top_dir, folder)
	head_files = bio.file_enum_by_ext(root_dir)
	for src_path in head_files:
		src_path_abs = os.path.join(top_dir, src_path)
		dst_path_abs = os.path.join(src_dir, src_path)
		if not os.path.exists(dst_path_abs):
			dst_dir = os.path.dirname(dst_path_abs)
			if not os.path.exists(dst_dir):
				os.makedirs(dst_dir)
			shutil.copyfile(src_path_abs, dst_path_abs)

def src_def(iar, macro):
	pass

#iar ldf test.ewp --image_file $PROJ_DIR$\oid_ps.bmp.bin,image_main_window,.text,4
def src_ldf(iar, *option):
	pass

#iar add test.ewp src/lib iar/ motor/ shell/ sys/ ...
def src_add(ewp, folder, *childs):
	"""
	folder := src/lib/
	childs := (
		'sys/sys.o',
		'sys/sys_timer.o',
		'sys/sys_hc32f460.o',
		'iar/',
		'common/',
		'shell/'
	)
	"""
	for child in childs:
		if bio.obj_check(child):
			obj_path = os.path.join(folder, child)
			src_path = bio.src_search(obj_path)
			assert(src_path is not None)
			src_path_abs = os.path.join(top_dir, src_path)
			dst_path_abs = os.path.join(src_dir, src_path)
			dst_dir = os.path.dirname(dst_path_abs)
			if not os.path.exists(dst_dir):
				os.makedirs(dst_dir)
			shutil.copyfile(src_path_abs, dst_path_abs)

	if True:
		#copy header files in current folder
		root_dir = os.path.join(top_dir, folder)
		head_files = bio.file_enum_by_ext(root_dir)
		for src_path in head_files:
			src_path_abs = os.path.join(top_dir, src_path)
			dst_path_abs = os.path.join(src_dir, src_path)
			if not os.path.exists(dst_path_abs):
				dst_dir = os.path.dirname(dst_path_abs)
				if not os.path.exists(dst_dir):
					os.makedirs(dst_dir)
				shutil.copyfile(src_path_abs, dst_path_abs)

cmd_list = {
	"clr" : src_clr,
	"set" : src_set,
	"get" : src_get,
	"add" : src_add,
	"inc" : src_inc,
	"def" : src_def,
	"ldf" : src_ldf,
}

if __name__ == '__main__':
	if len(sys.argv) < 2:
		print("wrong nr of parameters")
		usage()
		quit()

	cmd = sys.argv[1]
	if cmd not in cmd_list:
		print("wrong subcmd")
		usage()
		quit()

	func = cmd_list[cmd]
	fname = sys.argv[2]
	xml = etree.parse(fname)

	del(sys.argv[0:3])
	func(xml, *sys.argv)
	if cmd not in ["get"]: xml.write(fname)
