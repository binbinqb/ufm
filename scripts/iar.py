#!/usr/bin/python
#This file is used by bldc project to modify iar project file(*.ewp) according to the 'make xconfig' result
#miaofng@2010 initial version
#

import os, sys
from lxml import etree
import bio

#the same path viewed by different app
top_dir = os.getcwd()
dir_prefix = "$PROJ_DIR$/.."

def path_win(path):
	ret = "";
	size = len(path)
	for i in range(size):
		if (path[i] != '/'):
			ret = ret + path[i];
		else:
			ret = ret + '\\';
	return ret;

def iar_clr(iar):
	root = iar.getroot()
	#remove groups
	node_list = root.xpath("/project/group")
	for node in node_list:
		print('Group', node.xpath("name")[0].text, 'is removed!')
		root.remove(node)

	#remove c included directories
	node_list = root.xpath("//option/name[text()='CCIncludePath2']/..")
	for node in node_list:
		subnode_list = node.xpath("state")
		for subnode in subnode_list:
			print('CC Include Path', subnode.text, 'is removed!')
			node.remove(subnode)

	#remove asm included directories
	node_list = root.xpath("//option/name[text()='AUserIncludes']/..")
	for node in node_list:
		subnode_list = node.xpath("state")
		for subnode in subnode_list:
			print('Asm Include Path', subnode.text, 'is removed!')
			node.remove(subnode)

	#remove link options
	node_list = root.xpath("//option/name[text()='IlinkExtraOptions']/..")
	for node in node_list:
		subnode_list = node.xpath("state")
		for subnode in subnode_list:
			print('LD_FLAGS -=', subnode.text)
			node.remove(subnode)

#iar cfg stm32/lm3s
def iar_cfg(iar, cpu, icf = None):
	root = iar.getroot()
	#find chip select option
	node_list = root.xpath("//option/name[text()='OGChipSelectEditMenu']/../state")
	for node in node_list:
		print("cfg cpu: '%s'->'%s'" % (node.text, cpu))
		node.text = cpu

	#config icf file
	if icf:
		icf = os.path.join("$PROJ_DIR$/", icf)
		node_list = root.xpath("//option/name[text()='IlinkIcfFile']/../state")
		for node in node_list:
			print("cfg icf: '%s' -> '%s'" % (node.text, icf))
			node.text = icf

		node_list = root.xpath("//option/name[text()='IlinkIcfOverride']/../state")
		for node in node_list:
			node.text = "1"

def iar_set(iar, value, xpath):
	root = iar.getroot()
	#find chip select option
	node_list = root.xpath(xpath)
	if not node_list: print("\033[1;31m!!!iar_set error: not found ... %s\033[0m" % xpath)
	for node in node_list:
		print("iar_set: '%s = %s'" % (xpath, value))
		node.text = value.replace('"', '')

def iar_get(iar, xpath):
	root = iar.getroot()
	#find chip select option
	node_list = root.xpath(xpath)
	if not node_list: print("\033[1;31m!!!iar_set error: not found ... %s\033[0m" % xpath)
	for node in node_list:
		print(node.text.replace("\\", "/"))
		break

#iar inc test.ewp src/include/
def iar_inc(iar, folder):
	dname = os.path.join(dir_prefix, os.path.dirname(folder))
	root = iar.getroot()

	#find include dir option - c include
	node_list = root.xpath("//option/name[text()='CCIncludePath2']/..")
	for node in node_list:
		print("CCInclude += %s" % dname)
		subnode = etree.SubElement(node, "state")
		subnode.text = path_win(dname)

	#find include dir option - asm include
	node_list = root.xpath("//option/name[text()='AUserIncludes']/..")
	for node in node_list:
		#print("AUserInclude += '%s'" % dname)
		subnode = etree.SubElement(node, "state")
		subnode.text = path_win(dname)

def iar_pre_define(iar, macro):
	#print 'iar_pre_define()'
	root = iar.getroot();
	#find include dir option - c include
	opts = root.xpath("//option/name[text()='CCDefines']/..");
	nr_opts = len(opts);
	for i in range(nr_opts):
		opt = opts[i];
		print('macro += %s' % macro)
		state = etree.SubElement(opt, "state");
		state.text = macro;
	#write to original file
	#iar.write(fname)

#iar ldf test.ewp --image_file $PROJ_DIR$\oid_ps.bmp.bin,image_main_window,.text,4
def iar_link_extra(iar, *option):
	option = " ".join(option)
	root = iar.getroot()
	node_list = root.xpath("//option/name[text()='IlinkExtraOptions']/..")
	for node in node_list:
		print('IlinkExtraOptions += %s' % option)
		subnode = etree.SubElement(node, "state")
		subnode.text = path_win(option)

def iar_folder_search(root, folder):
	xpath = []
	dname = folder
	while dname != "":
		cname = os.path.basename(dname)
		dname = os.path.dirname(dname)
		if cname == "":
			cname = os.path.basename(dname)
			dname = os.path.dirname(dname)
		xpath.insert(0, "group[name='%s']" % cname)
	xpath.insert(0, "//project")
	xpath = "/".join(xpath)
	#print("iar: searching ... %s" % xpath)

	group = None
	node_list = root.xpath(xpath)
	if node_list: group = node_list[0]
	return group

def iar_folder_add(root, folder):
	"""
	folder := src/lib/
	"""
	group = iar_folder_search(root, folder)
	if group is None:
		cname = os.path.basename(folder) #child name
		dname = os.path.dirname(folder)
		if cname == "":
			cname  = os.path.basename(dname)
			dname = os.path.dirname(dname)

		dgroup = iar_folder_add(root, dname)
		cgroup = etree.SubElement(dgroup, "group")
		node   = etree.SubElement(cgroup, "name")
		node.text = cname
		group  = cgroup
	return group

#src/cpu/stm32l4xx/STM32L4xx_HAL_Driver/ += Src/stm32l4xx_ll_utils.o Src/stm32l4xx_ll_usb.o
#src/drivers/ += time_stm32l.o led.o console.o uart/
"""
<project>
	<group>
		<name>src</name>
		<group>
			<name>cpu</name>
			<group>
				<name>stm32l4xx</name>
				<file>
					<name>$PROJ_DIR$\..\src\cpu\stm32l4xx\CMSIS\Device\ST\Source\startup_stm32l431xx.s</name>
				</file>
				<file>
					<name>$PROJ_DIR$\..\src\cpu\stm32l4xx\stm32l4xx_it.c</name>
				</file>
			</group>
		</group>
	</group>
</project>
"""
def iar_add_redundant(iar, folder, *childs):
	print("%s += %s" % (folder, " ".join(childs)))
	root = iar.getroot()

	for child in childs:
		src_path = None
		if bio.obj_check(child):
			obj_path = os.path.join(folder, child)
			src_path = bio.src_search(obj_path)
			if src_path is None:
				src_path = obj_path

		if src_path:
			dname = os.path.dirname(src_path)
			group = iar_folder_add(root, dname)
			file = etree.SubElement(group, "file")
			etree.SubElement(file, "name").text = os.path.join(dir_prefix, src_path)

def iar_add_compact(iar, folder, *childs):
	root = iar.getroot()
	group = iar_folder_add(root, folder)

	has_obj = False
	for child in childs:
		src_path = None
		if bio.obj_check(child):
			obj_path = os.path.join(folder, child)
			src_path = bio.src_search(obj_path)
			if src_path is None:
				src_path = obj_path

		if src_path:
			print("group %s += %s" % (folder, src_path))
			src_name = os.path.basename(src_path)
			file = etree.SubElement(group, "file")
			etree.SubElement(file, "name").text = os.path.join(dir_prefix, src_path)
			has_obj = True

	#empty group, remove it
	if not has_obj:
		parent = group.xpath("..")[0]
		parent.remove(group)

def iar_add(iar, folder, *childs):
	return iar_add_compact(iar, folder, *childs)

cmd_list = {
	"clr" : iar_clr,
	"set" : iar_set,
	"get" : iar_get,
	"add" : iar_add,
	"inc" : iar_inc,
	"def" : iar_pre_define,
	"ldf" : iar_link_extra,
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
